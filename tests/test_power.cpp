#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <string>

#include "powerctl/power.hpp"

namespace {

const std::filesystem::path FIXTURES{"tests/fixtures"};

struct PathGuard {
    std::string saved;

    explicit PathGuard(std::string replacement) {
        if (const char* current = std::getenv("PATH"); current != nullptr)
            saved = current;
        setenv("PATH", replacement.c_str(), 1);
    }

    ~PathGuard() {
        if (!saved.empty())
            setenv("PATH", saved.c_str(), 1);
    }
};

} // namespace

TEST_CASE("power source from sysfs") {
    REQUIRE(powerctl::powerSourceOf(FIXTURES / "sys") == powerctl::PowerSource::Ac);
    REQUIRE(powerctl::powerSourceOf(FIXTURES / "sys_bat") == powerctl::PowerSource::Battery);
    REQUIRE(powerctl::powerSourceOf(FIXTURES / "empty") == powerctl::PowerSource::Unknown);
}

TEST_CASE("profile per source") {
    const auto config = powerctl::loadConfig({}).value();
    REQUIRE(powerctl::profileFor(config, powerctl::PowerSource::Ac) == "balanced");
    REQUIRE(powerctl::profileFor(config, powerctl::PowerSource::Battery) == "power-saver");
    REQUIRE(powerctl::profileFor(config, powerctl::PowerSource::Unknown) == "balanced");
}

TEST_CASE("dry run succeeds without powerprofilesctl") {
    const PathGuard guard{"/nonexistent"};
    const auto config = powerctl::loadConfig({}).value();
    REQUIRE(powerctl::applyProfile(config, powerctl::PowerSource::Battery, true).has_value());
}

TEST_CASE("missing powerprofilesctl is reported") {
    const PathGuard guard{"/nonexistent"};
    setenv("POWERCTL_HELPER", "/nonexistent/powerctl-helper", 1);
    const auto config = powerctl::loadConfig({}).value();
    const auto result = powerctl::applyProfile(config, powerctl::PowerSource::Ac, false);
    unsetenv("POWERCTL_HELPER");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == powerctl::Error::Spawn);
}

TEST_CASE("eco session unloads the gpu regardless of the source") {
    auto config = powerctl::loadConfig({}).value();
    REQUIRE(powerctl::powerShouldUnloadGpu(config, true));
    REQUIRE_FALSE(powerctl::powerShouldUnloadGpu(config, false));
    config.gpuEco = false;
    REQUIRE_FALSE(powerctl::powerShouldUnloadGpu(config, true));
}

TEST_CASE("source names") {
    REQUIRE(powerctl::sourceName(powerctl::PowerSource::Ac) == "ac");
    REQUIRE(powerctl::sourceName(powerctl::PowerSource::Battery) == "battery");
    REQUIRE(powerctl::sourceName(powerctl::PowerSource::Unknown) == "unknown");
}
