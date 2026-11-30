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

#include "niri-powerctl/config.hpp"
#include "niri-powerctl/watch.hpp"

namespace {

struct FakeState {
    std::vector<niri_powerctl::PowerSource> sources;
    std::size_t index{0};
    std::string current;
    std::string scripted;
    bool hasScripted{false};
    bool failApply{false};
    bool reloadAfterFirstApply{false};
    bool hasReloadConfig{false};
    niri_powerctl::Config reloadConfig;
    int applyCount{0};
    int sleepCount{0};
    std::vector<std::string> appliedProfiles;
    volatile sig_atomic_t stop{0};
    volatile sig_atomic_t reload{0};
};

niri_powerctl::WatchIo makeIo(FakeState& state) {
    niri_powerctl::WatchIo watchIo{
        .readSource =
            [&state] {
                const auto source = state.sources[std::min(state.index, state.sources.size() - 1)];
                if (state.index + 1 < state.sources.size())
                    ++state.index;
                return source;
            },
        .readProfile = [&state]() -> std::expected<std::string, niri_powerctl::Error> {
            if (state.hasScripted)
                state.current = state.scripted;
            return state.current;
        },
        .apply = [&state](niri_powerctl::PowerSource source, const niri_powerctl::Config& config)
            -> std::expected<void, niri_powerctl::Error> {
            ++state.applyCount;
            if (state.reloadAfterFirstApply && state.applyCount == 1)
                state.reload = 1;
            if (state.failApply)
                return std::unexpected(niri_powerctl::Error::Spawn);
            state.appliedProfiles.emplace_back(niri_powerctl::profileFor(config, source));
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
            [&state]() -> std::expected<niri_powerctl::Config, niri_powerctl::Error> {
            return state.reloadConfig;
        };
    }
    return watchIo;
}

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        const std::string pattern{
            (std::filesystem::temp_directory_path() / "niri-powerctl-watch-XXXXXX").string()};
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
    const auto config = niri_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {niri_powerctl::PowerSource::Ac,
                     niri_powerctl::PowerSource::Ac,
                     niri_powerctl::PowerSource::Battery,
                     niri_powerctl::PowerSource::Battery,
                     niri_powerctl::PowerSource::Ac};
    state.current = "balanced";
    auto io = makeIo(state);
    REQUIRE(niri_powerctl::watchRun(config, io, 5).has_value());
    REQUIRE(state.applyCount == 3);
    REQUIRE(state.current == "balanced");
    REQUIRE(state.sleepCount == 5);
}

TEST_CASE("manual profile survives until the source changes") {
    const auto config = niri_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {niri_powerctl::PowerSource::Ac,
                     niri_powerctl::PowerSource::Ac,
                     niri_powerctl::PowerSource::Ac};
    state.current = "balanced";
    state.scripted = "performance";
    state.hasScripted = true;
    auto io = makeIo(state);
    REQUIRE(niri_powerctl::watchRun(config, io, 3).has_value());
    REQUIRE(state.applyCount == 1);
    REQUIRE(state.current == "performance");
}

TEST_CASE("transition drops the manual profile") {
    const auto config = niri_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {niri_powerctl::PowerSource::Ac,
                     niri_powerctl::PowerSource::Ac,
                     niri_powerctl::PowerSource::Battery};
    state.current = "balanced";
    state.scripted = "performance";
    state.hasScripted = true;
    auto io = makeIo(state);
    REQUIRE(niri_powerctl::watchRun(config, io, 3).has_value());
    REQUIRE(state.applyCount == 2);
    REQUIRE(state.current == "power-saver");
}

TEST_CASE("failed apply backs off") {
    const auto config = niri_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources.assign(31, niri_powerctl::PowerSource::Ac);
    state.scripted = "power-saver";
    state.hasScripted = true;
    state.failApply = true;
    auto io = makeIo(state);
    REQUIRE(niri_powerctl::watchRun(config, io, 31).has_value());
    REQUIRE(state.applyCount == 3);
}

TEST_CASE("fail fast reports the apply error") {
    const auto config = niri_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {niri_powerctl::PowerSource::Ac};
    state.failApply = true;
    auto io = makeIo(state);
    io.failFast = true;
    const auto result = niri_powerctl::watchRun(config, io, 1);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == niri_powerctl::Error::Spawn);
}

TEST_CASE("stop flag ends the loop") {
    const auto config = niri_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {niri_powerctl::PowerSource::Ac};
    state.stop = 1;
    auto io = makeIo(state);
    REQUIRE(niri_powerctl::watchRun(config, io, 3).has_value());
    REQUIRE(state.applyCount == 0);
    REQUIRE(state.sleepCount == 0);
}

TEST_CASE("unknown source is skipped") {
    const auto config = niri_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {niri_powerctl::PowerSource::Unknown, niri_powerctl::PowerSource::Unknown};
    auto io = makeIo(state);
    REQUIRE(niri_powerctl::watchRun(config, io, 2).has_value());
    REQUIRE(state.applyCount == 0);
    REQUIRE(state.sleepCount == 2);
}

TEST_CASE("reload forces a transition") {
    const auto config = niri_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {niri_powerctl::PowerSource::Ac, niri_powerctl::PowerSource::Ac};
    state.current = "balanced";
    state.reloadAfterFirstApply = true;
    auto io = makeIo(state);
    REQUIRE(niri_powerctl::watchRun(config, io, 2).has_value());
    REQUIRE(state.applyCount == 2);
}

TEST_CASE("reload applies the reloaded configuration") {
    const auto config = niri_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {niri_powerctl::PowerSource::Ac, niri_powerctl::PowerSource::Ac};
    state.current = "balanced";
    state.reloadAfterFirstApply = true;
    state.hasReloadConfig = true;
    state.reloadConfig = config;
    state.reloadConfig.acProfile = "performance";
    auto io = makeIo(state);
    REQUIRE(niri_powerctl::watchRun(config, io, 2).has_value());
    REQUIRE(state.appliedProfiles == std::vector<std::string>{"balanced", "performance"});
    REQUIRE(state.current == "performance");
}

TEST_CASE("second lock is refused") {
    TempDir directory;
    const auto path = directory.path / "watch.lock";
    auto first = niri_powerctl::WatchLock::acquire(path);
    REQUIRE(first.has_value());
    auto second = niri_powerctl::WatchLock::acquire(path);
    REQUIRE_FALSE(second.has_value());
    REQUIRE(second.error() == niri_powerctl::Error::Busy);
}

TEST_CASE("running watch is detected through the held lock") {
    TempDir directory;
    const auto path = directory.path / "watch.lock";
    {
        auto lock = niri_powerctl::WatchLock::acquire(path);
        REQUIRE(lock.has_value());
        const auto running = niri_powerctl::watchRunning(path);
        REQUIRE(running.has_value());
        REQUIRE(*running == getpid());
    }
    REQUIRE_FALSE(niri_powerctl::watchRunning(path).has_value());
}

TEST_CASE("a stale pid without a lock is not a running watch") {
    TempDir directory;
    const auto path = directory.path / "watch.lock";
    {
        std::ofstream file{path};
        file << getpid() << "\n";
    }
    REQUIRE_FALSE(niri_powerctl::watchRunning(path).has_value());
    const auto result = niri_powerctl::watchReload(path);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == niri_powerctl::Error::NotFound);
}

TEST_CASE("reload signals the process holding the lock") {
    TempDir directory;
    const auto path = directory.path / "watch.lock";
    auto lock = niri_powerctl::WatchLock::acquire(path);
    REQUIRE(lock.has_value());

    gReloadSignals = 0;
    SigUsr1Counter counter;
    REQUIRE(counter.installed);
    const auto result = niri_powerctl::watchReload(path);
    REQUIRE(result.has_value());
    REQUIRE(gReloadSignals == 1);
}

TEST_CASE("reload without a lock file fails") {
    TempDir directory;
    const auto result = niri_powerctl::watchReload(directory.path / "missing.lock");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == niri_powerctl::Error::NotFound);
}
