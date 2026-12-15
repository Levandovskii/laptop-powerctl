#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <unistd.h>
#include <vector>

#include "laptop-powerctl/config.hpp"
#include "laptop-powerctl/watch.hpp"

namespace {

struct FakeState {
    std::vector<laptop_powerctl::PowerSource> sources;
    std::size_t index{0};
    std::string current;
    std::string scripted;
    bool hasScripted{false};
    std::vector<std::string> profileScript;
    std::size_t profileIndex{0};
    int readProfileCount{0};
    bool failApply{false};
    int failApplyLimit{-1};
    bool reloadAfterFirstApply{false};
    bool hasReloadConfig{false};
    laptop_powerctl::Config reloadConfig;
    int applyCount{0};
    int sleepCount{0};
    std::vector<std::string> appliedProfiles;
    volatile sig_atomic_t stop{0};
    volatile sig_atomic_t reload{0};
};

laptop_powerctl::WatchIo makeIo(FakeState& state) {
    laptop_powerctl::WatchIo watchIo{
        .readSource =
            [&state] {
                const auto source = state.sources[std::min(state.index, state.sources.size() - 1)];
                if (state.index + 1 < state.sources.size())
                    ++state.index;
                return source;
            },
        .readProfile = [&state]() -> std::expected<std::string, laptop_powerctl::Error> {
            ++state.readProfileCount;
            if (!state.profileScript.empty()) {
                const auto index = std::min(state.profileIndex, state.profileScript.size() - 1);
                state.current = state.profileScript[index];
                ++state.profileIndex;
            } else if (state.hasScripted) {
                state.current = state.scripted;
            }
            return state.current;
        },
        .apply = [&state](laptop_powerctl::PowerSource source,
                          const laptop_powerctl::Config& config)
            -> std::expected<void, laptop_powerctl::Error> {
            ++state.applyCount;
            if (state.reloadAfterFirstApply && state.applyCount == 1)
                state.reload = 1;
            if (state.failApply &&
                (state.failApplyLimit < 0 || state.applyCount <= state.failApplyLimit))
                return std::unexpected(laptop_powerctl::Error::Spawn);
            state.appliedProfiles.emplace_back(laptop_powerctl::profileFor(config, source));
            state.current = state.appliedProfiles.back();
            return {};
        },
        .reloadConfig = {},
        .sleep = [&state](std::chrono::milliseconds) { ++state.sleepCount; },
        .stopFlag = &state.stop,
        .reloadRequested = &state.reload,
    };
    if (state.hasReloadConfig) {
        watchIo.reloadConfig =
            [&state]() -> std::expected<laptop_powerctl::Config, laptop_powerctl::Error> {
            return state.reloadConfig;
        };
    }
    return watchIo;
}

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        const std::string pattern{
            (std::filesystem::temp_directory_path() / "laptop-powerctl-watch-XXXXXX").string()};
        std::vector<char> buffer{pattern.begin(), pattern.end()};
        buffer.push_back('\0');
        if (::mkdtemp(buffer.data()) == nullptr)
            throw std::runtime_error{"mkdtemp failed"};
        path = std::filesystem::path{buffer.data()};
    }

    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    TempDir(TempDir&&) = delete;
    TempDir& operator=(TempDir&&) = delete;
};

volatile sig_atomic_t gReloadSignals{0};

void countReloadSignal(int) {
    gReloadSignals = gReloadSignals + 1;
}

struct SigUsr1Counter {
    struct sigaction previous{};
    bool installed{false};

    SigUsr1Counter() {
        struct sigaction action{};
        action.sa_handler = countReloadSignal;
        sigemptyset(&action.sa_mask);
        installed = sigaction(SIGUSR1, &action, &previous) == 0;
    }

    ~SigUsr1Counter() {
        if (installed)
            sigaction(SIGUSR1, &previous, nullptr);
    }

    SigUsr1Counter(const SigUsr1Counter&) = delete;
    SigUsr1Counter& operator=(const SigUsr1Counter&) = delete;
};
}

TEST_CASE("policy is applied on transition") {
    const auto config = laptop_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {laptop_powerctl::PowerSource::Ac,
                     laptop_powerctl::PowerSource::Ac,
                     laptop_powerctl::PowerSource::Battery,
                     laptop_powerctl::PowerSource::Battery,
                     laptop_powerctl::PowerSource::Ac};
    state.current = "balanced";
    auto io = makeIo(state);
    REQUIRE(laptop_powerctl::watchRun(config, io, 5).has_value());
    REQUIRE(state.applyCount == 3);
    REQUIRE(state.current == "balanced");
    REQUIRE(state.sleepCount == 5);
}

TEST_CASE("manual profile survives until the source changes") {
    const auto config = laptop_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources.assign(31, laptop_powerctl::PowerSource::Ac);
    state.current = "balanced";
    state.scripted = "performance";
    state.hasScripted = true;
    auto io = makeIo(state);
    REQUIRE(laptop_powerctl::watchRun(config, io, 31).has_value());
    REQUIRE(state.applyCount == 1);
    REQUIRE(state.current == "performance");
}

TEST_CASE("transition drops the manual profile") {
    const auto config = laptop_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources.assign(16, laptop_powerctl::PowerSource::Ac);
    state.sources.push_back(laptop_powerctl::PowerSource::Battery);
    state.current = "balanced";
    state.scripted = "performance";
    state.hasScripted = true;
    auto io = makeIo(state);
    REQUIRE(laptop_powerctl::watchRun(config, io, 17).has_value());
    REQUIRE(state.applyCount == 2);
    REQUIRE(state.current == "power-saver");
}

TEST_CASE("failed apply backs off") {
    const auto config = laptop_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources.assign(31, laptop_powerctl::PowerSource::Ac);
    state.current = "balanced";
    state.failApply = true;
    auto io = makeIo(state);
    REQUIRE(laptop_powerctl::watchRun(config, io, 31).has_value());
    REQUIRE(state.applyCount == 3);
}

TEST_CASE("manual profile changed after a failure is kept") {
    const auto config = laptop_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources.assign(31, laptop_powerctl::PowerSource::Ac);
    state.profileScript = {"balanced", "performance"};
    state.failApply = true;
    auto io = makeIo(state);
    REQUIRE(laptop_powerctl::watchRun(config, io, 31).has_value());
    REQUIRE(state.applyCount == 1);
    REQUIRE(state.current == "performance");
}

TEST_CASE("failed apply retries a different current profile until the policy applies") {
    auto config = laptop_powerctl::loadConfig({}).value();
    config.acProfile = "performance";
    FakeState state;
    state.sources.assign(16, laptop_powerctl::PowerSource::Ac);
    state.current = "balanced";
    state.failApply = true;
    state.failApplyLimit = 1;
    auto io = makeIo(state);
    REQUIRE(laptop_powerctl::watchRun(config, io, 16).has_value());
    REQUIRE(state.applyCount == 2);
    REQUIRE(state.current == "performance");
    REQUIRE(state.appliedProfiles == std::vector<std::string>{"performance"});
}

TEST_CASE("a late failure with a matching profile keeps a manual change") {
    const auto config = laptop_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources.assign(31, laptop_powerctl::PowerSource::Ac);
    state.profileScript = {"balanced", "performance"};
    state.failApply = true;
    auto io = makeIo(state);
    REQUIRE(laptop_powerctl::watchRun(config, io, 31).has_value());
    REQUIRE(state.applyCount == 1);
    REQUIRE(state.current == "performance");
}

TEST_CASE("matching profile retries a failed apply only on the retry tick") {
    const auto config = laptop_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources.assign(16, laptop_powerctl::PowerSource::Ac);
    state.current = "balanced";
    state.failApply = true;
    auto io = makeIo(state);
    REQUIRE(laptop_powerctl::watchRun(config, io, 16).has_value());
    REQUIRE(state.applyCount == 2);
}

TEST_CASE("profile reads are sampled while healthy and per tick after failures") {
    const auto config = laptop_powerctl::loadConfig({}).value();
    {
        FakeState state;
        state.sources.assign(16, laptop_powerctl::PowerSource::Ac);
        state.current = "balanced";
        auto io = makeIo(state);
        REQUIRE(laptop_powerctl::watchRun(config, io, 16).has_value());
        REQUIRE(state.applyCount == 1);
        REQUIRE(state.readProfileCount == 1);
    }
    {
        FakeState state;
        state.sources.assign(6, laptop_powerctl::PowerSource::Ac);
        state.current = "balanced";
        state.failApply = true;
        auto io = makeIo(state);
        REQUIRE(laptop_powerctl::watchRun(config, io, 6).has_value());
        REQUIRE(state.applyCount == 1);
        REQUIRE(state.readProfileCount == 6);
    }
}

TEST_CASE("fail fast reports the apply error") {
    const auto config = laptop_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {laptop_powerctl::PowerSource::Ac};
    state.failApply = true;
    auto io = makeIo(state);
    io.failFast = true;
    const auto result = laptop_powerctl::watchRun(config, io, 1);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Spawn);
}

TEST_CASE("stop flag ends the loop") {
    const auto config = laptop_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {laptop_powerctl::PowerSource::Ac};
    state.stop = 1;
    auto io = makeIo(state);
    REQUIRE(laptop_powerctl::watchRun(config, io, 3).has_value());
    REQUIRE(state.applyCount == 0);
    REQUIRE(state.sleepCount == 0);
}

TEST_CASE("unknown source is skipped") {
    const auto config = laptop_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {laptop_powerctl::PowerSource::Unknown, laptop_powerctl::PowerSource::Unknown};
    auto io = makeIo(state);
    REQUIRE(laptop_powerctl::watchRun(config, io, 2).has_value());
    REQUIRE(state.applyCount == 0);
    REQUIRE(state.sleepCount == 2);
}

TEST_CASE("reload forces a transition") {
    const auto config = laptop_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {laptop_powerctl::PowerSource::Ac, laptop_powerctl::PowerSource::Ac};
    state.current = "balanced";
    state.reloadAfterFirstApply = true;
    auto io = makeIo(state);
    REQUIRE(laptop_powerctl::watchRun(config, io, 2).has_value());
    REQUIRE(state.applyCount == 2);
}

TEST_CASE("reload applies the reloaded configuration") {
    const auto config = laptop_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {laptop_powerctl::PowerSource::Ac, laptop_powerctl::PowerSource::Ac};
    state.current = "balanced";
    state.reloadAfterFirstApply = true;
    state.hasReloadConfig = true;
    state.reloadConfig = config;
    state.reloadConfig.acProfile = "performance";
    auto io = makeIo(state);
    REQUIRE(laptop_powerctl::watchRun(config, io, 2).has_value());
    REQUIRE(state.appliedProfiles == std::vector<std::string>{"balanced", "performance"});
    REQUIRE(state.current == "performance");
}

TEST_CASE("an unsecured lock directory is an io error") {
    TempDir directory;
    const auto homeFile = directory.path / "home";
    {
        std::ofstream file{homeFile};
        file << "not a directory";
    }
    const char* runtimeValue = std::getenv("XDG_RUNTIME_DIR");
    const bool hadRuntime = runtimeValue != nullptr;
    const std::string runtime = hadRuntime ? runtimeValue : std::string{};
    const char* homeValue = std::getenv("HOME");
    const bool hadHome = homeValue != nullptr;
    const std::string home = hadHome ? homeValue : std::string{};
    unsetenv("XDG_RUNTIME_DIR");
    setenv("HOME", homeFile.c_str(), 1);
    const auto path = laptop_powerctl::watchLockPath();
    if (hadRuntime)
        setenv("XDG_RUNTIME_DIR", runtime.c_str(), 1);
    else
        unsetenv("XDG_RUNTIME_DIR");
    if (hadHome)
        setenv("HOME", home.c_str(), 1);
    else
        unsetenv("HOME");
    REQUIRE_FALSE(path.has_value());
    REQUIRE(path.error() == laptop_powerctl::Error::Io);
}

TEST_CASE("second lock is refused") {
    TempDir directory;
    const auto path = directory.path / "watch.lock";
    auto first = laptop_powerctl::WatchLock::acquire(path);
    REQUIRE(first.has_value());
    auto second = laptop_powerctl::WatchLock::acquire(path);
    REQUIRE_FALSE(second.has_value());
    REQUIRE(second.error() == laptop_powerctl::Error::Busy);
}

TEST_CASE("running watch is detected through the held lock") {
    TempDir directory;
    const auto path = directory.path / "watch.lock";
    {
        auto lock = laptop_powerctl::WatchLock::acquire(path);
        REQUIRE(lock.has_value());
        const auto running = laptop_powerctl::watchRunning(path);
        REQUIRE(running.has_value());
        REQUIRE(*running == getpid());
    }
    REQUIRE_FALSE(laptop_powerctl::watchRunning(path).has_value());
}

TEST_CASE("a stale pid without a lock is not a running watch") {
    TempDir directory;
    const auto path = directory.path / "watch.lock";
    {
        std::ofstream file{path};
        file << getpid() << "\n";
    }
    REQUIRE_FALSE(laptop_powerctl::watchRunning(path).has_value());
    const auto result = laptop_powerctl::watchReload(path);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::NotFound);
}

TEST_CASE("reload signals the process holding the lock") {
    TempDir directory;
    const auto path = directory.path / "watch.lock";
    auto lock = laptop_powerctl::WatchLock::acquire(path);
    REQUIRE(lock.has_value());

    gReloadSignals = 0;
    SigUsr1Counter counter;
    REQUIRE(counter.installed);
    const auto result = laptop_powerctl::watchReload(path);
    REQUIRE(result.has_value());
    REQUIRE(gReloadSignals == 1);
}

TEST_CASE("reload without a lock file fails") {
    TempDir directory;
    const auto result = laptop_powerctl::watchReload(directory.path / "missing.lock");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::NotFound);
}
