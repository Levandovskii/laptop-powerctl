#include "laptop-powerctl/watch.hpp"

#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <thread>
#include <unistd.h>

#include <array>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "laptop-powerctl/exec.hpp"
#include "laptop-powerctl/log.hpp"

namespace laptop_powerctl {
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

}

enum class Action : std::uint8_t { Skip, Apply };

struct WatchState {
    PowerSource previous{PowerSource::Unknown};
    std::string overrideValue;
    std::optional<std::string> failureProfile;
    int failures{0};
    bool started{false};
};

namespace {

Action decideAction(
    const Config& config, WatchIo& watchIo, PowerSource source, int tick, WatchState& state) {
    const std::string desired{profileFor(config, source)};
    if (!state.started || source != state.previous) {
        state.overrideValue.clear();
        state.failures = 0;
        state.failureProfile.reset();
        return Action::Apply;
    }
    if (!watchIo.readProfile)
        return Action::Skip;
    if (state.failures == 0 && tick % DRIFT_RETRY_TICKS != 0)
        return Action::Skip;
    const auto current = watchIo.readProfile();
    if (!current)
        return Action::Skip;
    if (*current == desired) {
        if (state.failures > 0 && tick % DRIFT_RETRY_TICKS == 0)
            return Action::Apply;
        return Action::Skip;
    }
    if (!state.overrideValue.empty() && *current == state.overrideValue)
        return Action::Skip;
    if (state.failures > 0) {
        if (state.failureProfile && *current != *state.failureProfile) {
            state.overrideValue = *current;
            state.failures = 0;
            state.failureProfile.reset();
            logInfo("keeping manually selected profile {} until the power source changes",
                    *current);
            return Action::Skip;
        }
        return tick % DRIFT_RETRY_TICKS == 0 ? Action::Apply : Action::Skip;
    }
    if (state.overrideValue.empty()) {
        state.overrideValue = *current;
        state.failureProfile.reset();
        logInfo("keeping manually selected profile {} until the power source changes", *current);
        return Action::Skip;
    }
    return tick % DRIFT_RETRY_TICKS == 0 ? Action::Apply : Action::Skip;
}

bool lockHeld(const std::filesystem::path& lockPath) {
    const int descriptor = open(lockPath.c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    if (descriptor < 0)
        return false;
    bool held{false};
    if (flock(descriptor, LOCK_EX | LOCK_NB) == 0) {
        flock(descriptor, LOCK_UN);
    } else {
        held = errno == EWOULDBLOCK;
    }
    close(descriptor);
    return held;
}

std::optional<pid_t> lockedPid(const std::filesystem::path& lockPath) {
    const int descriptor = open(lockPath.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (descriptor < 0)
        return std::nullopt;
    std::array<char, 32> buffer{};
    const ssize_t count = read(descriptor, buffer.data(), buffer.size() - 1);
    close(descriptor);
    if (count <= 0)
        return std::nullopt;
    std::string_view text{buffer.data(), static_cast<std::size_t>(count)};
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' '))
        text.remove_suffix(1);
    int pid{0};
    const auto [pointer, error] = std::from_chars(text.data(), text.data() + text.size(), pid);
    if (error != std::errc{} || pointer != text.data() + text.size() || pid <= 0)
        return std::nullopt;
    return static_cast<pid_t>(pid);
}

bool ensurePrivateDirectory(const std::filesystem::path& directory) {
    std::error_code error;
    if (!directory.parent_path().empty()) {
        std::filesystem::create_directories(directory.parent_path(), error);
        if (error)
            return false;
    }
    if (::mkdir(directory.c_str(), 0700) == 0)
        return true;
    if (errno != EEXIST)
        return false;
    struct stat info{};
    if (::lstat(directory.c_str(), &info) != 0 || !S_ISDIR(info.st_mode) || info.st_uid != getuid())
        return false;
    if ((info.st_mode & static_cast<mode_t>(0777)) != static_cast<mode_t>(0700) &&
        ::chmod(directory.c_str(), 0700) != 0)
        return false;
    return true;
}

}

void reloadIfRequested(Config& config, WatchIo& watchIo, WatchState& state) {
    if (watchIo.reloadRequested == nullptr || *watchIo.reloadRequested == 0)
        return;
    *watchIo.reloadRequested = 0;
    if (watchIo.reloadConfig) {
        auto reloaded = watchIo.reloadConfig();
        if (reloaded)
            config = std::move(*reloaded);
        else
            logWarn("cannot reload the configuration: {}", describe(reloaded.error()));
    }
    state.started = false;
    state.failures = 0;
    state.failureProfile.reset();
    state.overrideValue.clear();
}

namespace {

std::expected<void, Error>
recordApplyResult(WatchState& state, WatchIo& watchIo, const std::expected<void, Error>& applied) {
    if (applied) {
        state.failures = 0;
        state.failureProfile.reset();
        return {};
    }
    if (watchIo.failFast)
        return std::unexpected(applied.error());
    ++state.failures;
    state.failureProfile.reset();
    if (watchIo.readProfile) {
        const auto current = watchIo.readProfile();
        if (current)
            state.failureProfile = *current;
    }
    return {};
}

}

std::expected<void, Error> watchRun(Config config, WatchIo& watchIo, int maxTicks) {
    WatchState state;
    for (int tick = 0; maxTicks < 0 || tick < maxTicks; ++tick) {
        if (watchIo.stopFlag != nullptr && *watchIo.stopFlag != 0)
            return {};
        reloadIfRequested(config, watchIo, state);
        const PowerSource source = watchIo.readSource();
        if (source == PowerSource::Unknown) {
            watchIo.sleep(std::chrono::milliseconds{config.pollIntervalMs});
            continue;
        }
        if (decideAction(config, watchIo, source, tick, state) == Action::Apply) {
            if (const auto applied =
                    recordApplyResult(state, watchIo, watchIo.apply(source, config));
                !applied)
                return applied;
        }
        state.previous = source;
        state.started = true;
        watchIo.sleep(std::chrono::milliseconds{config.pollIntervalMs});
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
    const int descriptor = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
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

std::expected<std::filesystem::path, Error> watchLockPath() {
    if (const char* runtime = std::getenv("XDG_RUNTIME_DIR");
        runtime != nullptr && *runtime != '\0')
        return std::filesystem::path{runtime} / "laptop-powerctl-watch.lock";
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0') {
        const auto cache = std::filesystem::path{home} / ".cache" / "laptop-powerctl";
        if (!ensurePrivateDirectory(cache))
            return std::unexpected(Error::Io);
        return cache / "watch.lock";
    }
    const auto directory = std::filesystem::path{"/tmp"} /
                           ("laptop-powerctl-" + std::to_string(static_cast<long long>(getuid())));
    if (!ensurePrivateDirectory(directory))
        return std::unexpected(Error::Io);
    return directory / "watch.lock";
}

std::optional<pid_t> watchRunning(const std::filesystem::path& lockPath) {
    if (!lockHeld(lockPath))
        return std::nullopt;
    return lockedPid(lockPath);
}

std::expected<void, Error> watchReload(const std::filesystem::path& lockPath) {
    if (!lockHeld(lockPath))
        return std::unexpected(Error::NotFound);
    const auto pid = lockedPid(lockPath);
    if (!pid)
        return std::unexpected(Error::NotFound);
    if (kill(*pid, SIGUSR1) != 0) {
        if (errno == ESRCH)
            return std::unexpected(Error::NotFound);
        return std::unexpected(Error::Io);
    }
    return {};
}

std::expected<void, Error> runWatch(Config config,
                                    const std::vector<std::filesystem::path>& layers,
                                    const std::filesystem::path& sysfsRoot,
                                    bool once) {
    installHandlers();
    std::optional<WatchLock> lock;
    if (!once) {
        const auto path = watchLockPath();
        if (!path)
            return std::unexpected(path.error());
        auto acquired = WatchLock::acquire(*path);
        if (!acquired)
            return std::unexpected(acquired.error());
        lock.emplace(std::move(*acquired));
    }
    WatchIo watchIo{
        .readSource = [&sysfsRoot] { return powerSourceOf(sysfsRoot); },
        .readProfile =
            [] {
                const std::array<std::string, 2> command{"powerprofilesctl", "get"};
                const auto captured = runCaptured(command);
                if (!captured || captured->status != 0)
                    return std::expected<std::string, Error>{std::unexpected(Error::NotFound)};
                std::string text = captured->text;
                while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
                    text.pop_back();
                if (text.empty())
                    return std::expected<std::string, Error>{std::unexpected(Error::NotFound)};
                return std::expected<std::string, Error>{text};
            },
        .apply =
            [&sysfsRoot](PowerSource source, const Config& active) {
                return applyPolicy(active, sysfsRoot, source, false);
            },
        .reloadConfig = [&layers] { return loadConfig(layers); },
        .sleep = [](std::chrono::milliseconds duration) { std::this_thread::sleep_for(duration); },
        .stopFlag = &gStopRequested,
        .reloadRequested = &gReloadRequested,
        .failFast = once,
    };
    return watchRun(std::move(config), watchIo, once ? 1 : -1);
}

}
