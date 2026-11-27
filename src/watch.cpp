#include "powerctl/watch.hpp"

#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/file.h>
#include <thread>
#include <unistd.h>

#include <array>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <string_view>
#include <utility>

#include "powerctl/exec.hpp"
#include "powerctl/log.hpp"

namespace powerctl {
namespace {

constexpr int DRIFT_RETRY_TICKS{15};

volatile sig_atomic_t gStopRequested{0};
volatile sig_atomic_t gReloadRequested{0};

void handleStop(int signalNumber) {
    (void)signalNumber;
    gStopRequested = 1;
}

void handleReload(int signalNumber) {
    (void)signalNumber;
    gReloadRequested = 1;
}

void installHandlers() {
    struct sigaction stopAction{};
    stopAction.sa_handler = handleStop;
    sigaction(SIGINT, &stopAction, nullptr);
    sigaction(SIGTERM, &stopAction, nullptr);

    struct sigaction reloadAction{};
    reloadAction.sa_handler = handleReload;
    sigaction(SIGUSR1, &reloadAction, nullptr);
}

} // namespace

enum class Action { Skip, Apply };

struct WatchState {
    PowerSource previous{PowerSource::Unknown};
    std::string overrideValue;
    int failures{0};
    bool started{false};
};

namespace {

Action decideAction(const Config& config, WatchIo& io, PowerSource source, int tick,
                    WatchState& state) {
    const std::string desired{profileFor(config, source)};
    if (!state.started || source != state.previous) {
        state.overrideValue.clear();
        return Action::Apply;
    }
    if (!io.readProfile)
        return Action::Skip;
    const auto current = io.readProfile();
    if (!current)
        return Action::Skip;
    if (*current == desired)
        return Action::Skip;
    if (!state.overrideValue.empty() && *current == state.overrideValue)
        return Action::Skip;
    if (state.failures == 0) {
        state.overrideValue = *current;
        logInfo("keeping manually selected profile {} until the power source changes", *current);
        return Action::Skip;
    }
    return tick % DRIFT_RETRY_TICKS == 0 ? Action::Apply : Action::Skip;
}

}

std::expected<void, Error> watchRun(const Config& config, WatchIo& io, int maxTicks) {
    WatchState state;
    for (int tick = 0; maxTicks < 0 || tick < maxTicks; ++tick) {
        if (io.stopFlag != nullptr && *io.stopFlag != 0)
            return {};
        if (io.reloadRequested != nullptr && *io.reloadRequested != 0) {
            *io.reloadRequested = 0;
            state.started = false;
        }
        const PowerSource source = io.readSource();
        if (source == PowerSource::Unknown) {
            io.sleep(std::chrono::milliseconds{config.pollIntervalMs});
            continue;
        }
        if (decideAction(config, io, source, tick, state) == Action::Apply) {
            const auto applied = io.apply(source);
            if (!applied) {
                if (io.failFast)
                    return std::unexpected(applied.error());
                ++state.failures;
            } else {
                state.failures = 0;
            }
        }
        state.previous = source;
        state.started = true;
        io.sleep(std::chrono::milliseconds{config.pollIntervalMs});
    }
    return {};
}

WatchLock::WatchLock(int descriptor, std::filesystem::path path)
    : m_descriptor{descriptor}, m_path{std::move(path)} {
}

WatchLock::WatchLock(WatchLock&& other) noexcept
    : m_descriptor{std::exchange(other.m_descriptor, -1)}, m_path{std::move(other.m_path)} {
}

WatchLock::~WatchLock() {
    if (m_descriptor >= 0)
        close(m_descriptor);
}

std::expected<WatchLock, Error> WatchLock::acquire(const std::filesystem::path& path) {
    const int descriptor = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (descriptor < 0)
        return std::unexpected(Error::Io);
    if (flock(descriptor, LOCK_EX | LOCK_NB) != 0) {
        close(descriptor);
        return std::unexpected(Error::Busy);
    }
    const std::string text = std::to_string(getpid()) + "\n";
    if (ftruncate(descriptor, 0) != 0) {
        close(descriptor);
        return std::unexpected(Error::Io);
    }
    if (write(descriptor, text.data(), text.size()) != static_cast<ssize_t>(text.size())) {
        close(descriptor);
        return std::unexpected(Error::Io);
    }
    return WatchLock{descriptor, path};
}

std::filesystem::path watchLockPath() {
    if (const char* runtime = std::getenv("XDG_RUNTIME_DIR");
        runtime != nullptr && *runtime != '\0')
        return std::filesystem::path{runtime} / "powerctl-watch.lock";
    return std::filesystem::temp_directory_path() / "powerctl-watch.lock";
}

std::optional<pid_t> watchRunning(const std::filesystem::path& lockPath) {
    std::ifstream file{lockPath};
    if (!file)
        return std::nullopt;
    int pid{0};
    if (!(file >> pid) || pid <= 0)
        return std::nullopt;
    if (kill(static_cast<pid_t>(pid), 0) != 0 && errno != EPERM)
        return std::nullopt;
    return static_cast<pid_t>(pid);
}

std::expected<void, Error> watchReload(const std::filesystem::path& lockPath) {
    std::ifstream file{lockPath};
    if (!file)
        return std::unexpected(Error::NotFound);
    int pid{0};
    if (!(file >> pid) || pid <= 0)
        return std::unexpected(Error::NotFound);
    if (kill(pid, SIGUSR1) != 0)
        return std::unexpected(Error::Io);
    return {};
}

std::expected<void, Error>
runWatch(const Config& config, const std::filesystem::path& sysfsRoot, bool once) {
    installHandlers();
    std::optional<WatchLock> lock;
    if (!once) {
        auto acquired = WatchLock::acquire(watchLockPath());
        if (!acquired)
            return std::unexpected(acquired.error());
        lock.emplace(std::move(*acquired));
    }
    WatchIo io{
        .readSource = [&sysfsRoot] { return powerSourceOf(sysfsRoot); },
        .readProfile =
            [] {
                const std::array<std::string, 2> command{"powerprofilesctl", "get"};
                const auto captured = runCaptured(command);
                if (!captured || captured->status != 0)
                    return std::expected<std::string, Error>{
                        std::unexpected(Error::NotFound)};
                std::string text = captured->text;
                while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
                    text.pop_back();
                if (text.empty())
                    return std::expected<std::string, Error>{
                        std::unexpected(Error::NotFound)};
                return std::expected<std::string, Error>{text};
            },
        .apply = [&config, &sysfsRoot](
                     PowerSource source) { return applyPolicy(config, sysfsRoot, source, false); },
        .sleep = [](std::chrono::milliseconds duration) { std::this_thread::sleep_for(duration); },
        .stopFlag = &gStopRequested,
        .reloadRequested = &gReloadRequested,
        .failFast = once,
    };
    return watchRun(config, io, once ? 1 : -1);
}

} // namespace powerctl
