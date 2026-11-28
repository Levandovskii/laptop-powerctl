#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <fstream>
#include <unistd.h>
#include <filesystem>
#include <string>
#include <vector>

#include "npowerctl/config.hpp"
#include "npowerctl/watch.hpp"

namespace {

struct FakeState {
    std::vector<npowerctl::PowerSource> sources;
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

npowerctl::WatchIo makeIo(const npowerctl::Config& config, FakeState& state) {
    return npowerctl::WatchIo{
        .readSource =
            [&state] {
                const auto source = state.sources[std::min(state.index, state.sources.size() - 1)];
                if (state.index + 1 < state.sources.size())
                    ++state.index;
                return source;
            },
        .readProfile = [&state]() -> std::expected<std::string, npowerctl::Error> {
            if (state.hasScripted)
                state.current = state.scripted;
            return state.current;
        },
        .apply = [&config,
                  &state](npowerctl::PowerSource source) -> std::expected<void, npowerctl::Error> {
            ++state.applyCount;
            if (state.reloadAfterFirstApply && state.applyCount == 1)
                state.reload = 1;
            if (state.failApply)
                return std::unexpected(npowerctl::Error::Spawn);
            state.current = std::string{npowerctl::profileFor(config, source)};
            return {};
        },
        .sleep = [&state](std::chrono::milliseconds) { ++state.sleepCount; },
        .stopFlag = &state.stop,
        .reloadRequested = &state.reload,
    };
}

} // namespace

TEST_CASE("policy is applied on transition") {
    const auto config = npowerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {npowerctl::PowerSource::Ac,
                     npowerctl::PowerSource::Ac,
                     npowerctl::PowerSource::Battery,
                     npowerctl::PowerSource::Battery,
                     npowerctl::PowerSource::Ac};
    state.current = "balanced";
    auto io = makeIo(config, state);
    REQUIRE(npowerctl::watchRun(config, io, 5).has_value());
    REQUIRE(state.applyCount == 3);
    REQUIRE(state.current == "balanced");
    REQUIRE(state.sleepCount == 5);
}

TEST_CASE("manual profile survives until the source changes") {
    const auto config = npowerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {
        npowerctl::PowerSource::Ac, npowerctl::PowerSource::Ac, npowerctl::PowerSource::Ac};
    state.current = "balanced";
    state.scripted = "performance";
    state.hasScripted = true;
    auto io = makeIo(config, state);
    REQUIRE(npowerctl::watchRun(config, io, 3).has_value());
    REQUIRE(state.applyCount == 1);
    REQUIRE(state.current == "performance");
}

TEST_CASE("transition drops the manual profile") {
    const auto config = npowerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {
        npowerctl::PowerSource::Ac, npowerctl::PowerSource::Ac, npowerctl::PowerSource::Battery};
    state.current = "balanced";
    state.scripted = "performance";
    state.hasScripted = true;
    auto io = makeIo(config, state);
    REQUIRE(npowerctl::watchRun(config, io, 3).has_value());
    REQUIRE(state.applyCount == 2);
    REQUIRE(state.current == "power-saver");
}

TEST_CASE("failed apply backs off") {
    const auto config = npowerctl::loadConfig({}).value();
    FakeState state;
    state.sources.assign(31, npowerctl::PowerSource::Ac);
    state.scripted = "power-saver";
    state.hasScripted = true;
    state.failApply = true;
    auto io = makeIo(config, state);
    REQUIRE(npowerctl::watchRun(config, io, 31).has_value());
    REQUIRE(state.applyCount == 3);
}

TEST_CASE("fail fast reports the apply error") {
    const auto config = npowerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {npowerctl::PowerSource::Ac};
    state.failApply = true;
    auto io = makeIo(config, state);
    io.failFast = true;
    const auto result = npowerctl::watchRun(config, io, 1);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == npowerctl::Error::Spawn);
}

TEST_CASE("stop flag ends the loop") {
    const auto config = npowerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {npowerctl::PowerSource::Ac};
    state.stop = 1;
    auto io = makeIo(config, state);
    REQUIRE(npowerctl::watchRun(config, io, 3).has_value());
    REQUIRE(state.applyCount == 0);
    REQUIRE(state.sleepCount == 0);
}

TEST_CASE("unknown source is skipped") {
    const auto config = npowerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {npowerctl::PowerSource::Unknown, npowerctl::PowerSource::Unknown};
    auto io = makeIo(config, state);
    REQUIRE(npowerctl::watchRun(config, io, 2).has_value());
    REQUIRE(state.applyCount == 0);
    REQUIRE(state.sleepCount == 2);
}

TEST_CASE("reload forces a transition") {
    const auto config = npowerctl::loadConfig({}).value();
    FakeState state;
    state.sources = {npowerctl::PowerSource::Ac, npowerctl::PowerSource::Ac};
    state.current = "balanced";
    state.reloadAfterFirstApply = true;
    auto io = makeIo(config, state);
    REQUIRE(npowerctl::watchRun(config, io, 2).has_value());
    REQUIRE(state.applyCount == 2);
}

TEST_CASE("second lock is refused") {
    const auto directory = std::filesystem::temp_directory_path() / "npowerctl-watch-lock-test";
    std::filesystem::create_directories(directory);
    const auto path = directory / "watch.lock";
    auto first = npowerctl::WatchLock::acquire(path);
    REQUIRE(first.has_value());
    auto second = npowerctl::WatchLock::acquire(path);
    REQUIRE_FALSE(second.has_value());
    REQUIRE(second.error() == npowerctl::Error::Busy);
    std::filesystem::remove_all(directory);
}

TEST_CASE("running watch is detected through the lock file") {
    const auto directory = std::filesystem::temp_directory_path() / "npowerctl-watch-state";
    std::filesystem::create_directories(directory);
    const auto path = directory / "watch.lock";
    {
        std::ofstream file{path};
        file << getpid() << "\n";
    }
    REQUIRE(npowerctl::watchRunning(path).has_value());
    REQUIRE(*npowerctl::watchRunning(path) == getpid());
    std::filesystem::remove_all(directory);
    REQUIRE_FALSE(npowerctl::watchRunning(path).has_value());
}

TEST_CASE("reload without a lock file fails") {
    const auto result =
        npowerctl::watchReload(std::filesystem::temp_directory_path() / "npowerctl-missing.lock");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == npowerctl::Error::NotFound);
}
