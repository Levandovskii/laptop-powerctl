#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <fstream>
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
    int applyCount{0};
    int sleepCount{0};
    volatile sig_atomic_t stop{0};
    volatile sig_atomic_t reload{0};
};

niri_powerctl::WatchIo makeIo(const niri_powerctl::Config& config, FakeState& state) {
    return niri_powerctl::WatchIo{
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
        .apply = [&config, &state](niri_powerctl::PowerSource source)
            -> std::expected<void, niri_powerctl::Error> {
            ++state.applyCount;
            if (state.reloadAfterFirstApply && state.applyCount == 1)
                state.reload = 1;
            if (state.failApply)
                return std::unexpected(niri_powerctl::Error::Spawn);
            state.current = std::string{niri_powerctl::profileFor(config, source)};
            return {};
        },
        .sleep = [&state](std::chrono::milliseconds) { ++state.sleepCount; },
        .stopFlag = &state.stop,
        .reloadRequested = &state.reload,
    };
}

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
    auto io = makeIo(config, state);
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
    auto io = makeIo(config, state);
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
    auto io = makeIo(config, state);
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
    auto io = makeIo(config, state);
    REQUIRE(niri_powerctl::watchRun(config, io, 31).has_value());
    REQUIRE(state.applyCount == 3);
}

TEST_CASE("fail fast reports the apply error") {
    const auto config = niri_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {niri_powerctl::PowerSource::Ac};
    state.failApply = true;
    auto io = makeIo(config, state);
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
    auto io = makeIo(config, state);
    REQUIRE(niri_powerctl::watchRun(config, io, 3).has_value());
    REQUIRE(state.applyCount == 0);
    REQUIRE(state.sleepCount == 0);
}

TEST_CASE("unknown source is skipped") {
    const auto config = niri_powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {niri_powerctl::PowerSource::Unknown, niri_powerctl::PowerSource::Unknown};
    auto io = makeIo(config, state);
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
    auto io = makeIo(config, state);
    REQUIRE(niri_powerctl::watchRun(config, io, 2).has_value());
    REQUIRE(state.applyCount == 2);
}

TEST_CASE("second lock is refused") {
    const auto directory = std::filesystem::temp_directory_path() / "niri-powerctl-watch-lock-test";
    std::filesystem::create_directories(directory);
    const auto path = directory / "watch.lock";
    auto first = niri_powerctl::WatchLock::acquire(path);
    REQUIRE(first.has_value());
    auto second = niri_powerctl::WatchLock::acquire(path);
    REQUIRE_FALSE(second.has_value());
    REQUIRE(second.error() == niri_powerctl::Error::Busy);
    std::filesystem::remove_all(directory);
}

TEST_CASE("running watch is detected through the lock file") {
    const auto directory = std::filesystem::temp_directory_path() / "niri-powerctl-watch-state";
    std::filesystem::create_directories(directory);
    const auto path = directory / "watch.lock";
    {
        std::ofstream file{path};
        file << getpid() << "\n";
    }
    REQUIRE(niri_powerctl::watchRunning(path).has_value());
    REQUIRE(*niri_powerctl::watchRunning(path) == getpid());
    std::filesystem::remove_all(directory);
    REQUIRE_FALSE(niri_powerctl::watchRunning(path).has_value());
}

TEST_CASE("reload without a lock file fails") {
    const auto result = niri_powerctl::watchReload(std::filesystem::temp_directory_path() /
                                                   "niri-powerctl-missing.lock");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == niri_powerctl::Error::NotFound);
}
