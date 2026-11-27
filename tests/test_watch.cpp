#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <fstream>
#include <unistd.h>
#include <filesystem>
#include <string>
#include <vector>

#include "powerctl/config.hpp"
#include "powerctl/watch.hpp"

namespace {

struct FakeState {
    std::vector<powerctl::PowerSource> sources;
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

powerctl::WatchIo makeIo(const powerctl::Config& config, FakeState& state) {
    return powerctl::WatchIo{
        .readSource =
            [&state] {
                const auto source = state.sources[std::min(state.index, state.sources.size() - 1)];
                if (state.index + 1 < state.sources.size())
                    ++state.index;
                return source;
            },
        .readProfile = [&state]() -> std::expected<std::string, powerctl::Error> {
            if (state.hasScripted)
                state.current = state.scripted;
            return state.current;
        },
        .apply = [&config,
                  &state](powerctl::PowerSource source) -> std::expected<void, powerctl::Error> {
            ++state.applyCount;
            if (state.reloadAfterFirstApply && state.applyCount == 1)
                state.reload = 1;
            if (state.failApply)
                return std::unexpected(powerctl::Error::Spawn);
            state.current = std::string{powerctl::profileFor(config, source)};
            return {};
        },
        .sleep = [&state](std::chrono::milliseconds) { ++state.sleepCount; },
        .stopFlag = &state.stop,
        .reloadRequested = &state.reload,
    };
}

} // namespace

TEST_CASE("policy is applied on transition") {
    const auto config = powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {powerctl::PowerSource::Ac,
                     powerctl::PowerSource::Ac,
                     powerctl::PowerSource::Battery,
                     powerctl::PowerSource::Battery,
                     powerctl::PowerSource::Ac};
    state.current = "balanced";
    auto io = makeIo(config, state);
    REQUIRE(powerctl::watchRun(config, io, 5).has_value());
    REQUIRE(state.applyCount == 3);
    REQUIRE(state.current == "balanced");
    REQUIRE(state.sleepCount == 5);
}

TEST_CASE("manual profile survives until the source changes") {
    const auto config = powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {
        powerctl::PowerSource::Ac, powerctl::PowerSource::Ac, powerctl::PowerSource::Ac};
    state.current = "balanced";
    state.scripted = "performance";
    state.hasScripted = true;
    auto io = makeIo(config, state);
    REQUIRE(powerctl::watchRun(config, io, 3).has_value());
    REQUIRE(state.applyCount == 1);
    REQUIRE(state.current == "performance");
}

TEST_CASE("transition drops the manual profile") {
    const auto config = powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {
        powerctl::PowerSource::Ac, powerctl::PowerSource::Ac, powerctl::PowerSource::Battery};
    state.current = "balanced";
    state.scripted = "performance";
    state.hasScripted = true;
    auto io = makeIo(config, state);
    REQUIRE(powerctl::watchRun(config, io, 3).has_value());
    REQUIRE(state.applyCount == 2);
    REQUIRE(state.current == "power-saver");
}

TEST_CASE("failed apply backs off") {
    const auto config = powerctl::loadConfig({}).value();
    FakeState state;
    state.sources.assign(31, powerctl::PowerSource::Ac);
    state.scripted = "power-saver";
    state.hasScripted = true;
    state.failApply = true;
    auto io = makeIo(config, state);
    REQUIRE(powerctl::watchRun(config, io, 31).has_value());
    REQUIRE(state.applyCount == 3);
}

TEST_CASE("fail fast reports the apply error") {
    const auto config = powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {powerctl::PowerSource::Ac};
    state.failApply = true;
    auto io = makeIo(config, state);
    io.failFast = true;
    const auto result = powerctl::watchRun(config, io, 1);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == powerctl::Error::Spawn);
}

TEST_CASE("stop flag ends the loop") {
    const auto config = powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {powerctl::PowerSource::Ac};
    state.stop = 1;
    auto io = makeIo(config, state);
    REQUIRE(powerctl::watchRun(config, io, 3).has_value());
    REQUIRE(state.applyCount == 0);
    REQUIRE(state.sleepCount == 0);
}

TEST_CASE("unknown source is skipped") {
    const auto config = powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {powerctl::PowerSource::Unknown, powerctl::PowerSource::Unknown};
    auto io = makeIo(config, state);
    REQUIRE(powerctl::watchRun(config, io, 2).has_value());
    REQUIRE(state.applyCount == 0);
    REQUIRE(state.sleepCount == 2);
}

TEST_CASE("reload forces a transition") {
    const auto config = powerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {powerctl::PowerSource::Ac, powerctl::PowerSource::Ac};
    state.current = "balanced";
    state.reloadAfterFirstApply = true;
    auto io = makeIo(config, state);
    REQUIRE(powerctl::watchRun(config, io, 2).has_value());
    REQUIRE(state.applyCount == 2);
}

TEST_CASE("second lock is refused") {
    const auto directory = std::filesystem::temp_directory_path() / "powerctl-watch-lock-test";
    std::filesystem::create_directories(directory);
    const auto path = directory / "watch.lock";
    auto first = powerctl::WatchLock::acquire(path);
    REQUIRE(first.has_value());
    auto second = powerctl::WatchLock::acquire(path);
    REQUIRE_FALSE(second.has_value());
    REQUIRE(second.error() == powerctl::Error::Busy);
    std::filesystem::remove_all(directory);
}

TEST_CASE("running watch is detected through the lock file") {
    const auto directory = std::filesystem::temp_directory_path() / "powerctl-watch-state";
    std::filesystem::create_directories(directory);
    const auto path = directory / "watch.lock";
    {
        std::ofstream file{path};
        file << getpid() << "\n";
    }
    REQUIRE(powerctl::watchRunning(path).has_value());
    REQUIRE(*powerctl::watchRunning(path) == getpid());
    std::filesystem::remove_all(directory);
    REQUIRE_FALSE(powerctl::watchRunning(path).has_value());
}

TEST_CASE("reload without a lock file fails") {
    const auto result =
        powerctl::watchReload(std::filesystem::temp_directory_path() / "powerctl-missing.lock");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == powerctl::Error::NotFound);
}
