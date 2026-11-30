#include <catch2/catch_test_macros.hpp>

#include <filesystem>

#include "niri-powerctl/config.hpp"

namespace {

const std::filesystem::path FIXTURES{"tests/fixtures"};

}

TEST_CASE("config defaults") {
    const auto config = niri_powerctl::loadConfig({"/nonexistent/niri-powerctl.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->acProfile == "balanced");
    REQUIRE(config->batteryProfile == "power-saver");
    REQUIRE(config->batteryMode.empty());
    REQUIRE(config->pollIntervalMs == 2000);
    REQUIRE(config->gpuEco);
}

TEST_CASE("user layer overrides system layer") {
    const auto config =
        niri_powerctl::loadConfig({FIXTURES / "system.conf", FIXTURES / "user.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->batteryProfile == "power-saver");
    REQUIRE(config->acProfile == "balanced");
    REQUIRE(config->pollIntervalMs == 1500);
    REQUIRE(config->origins.at("POLL_INTERVAL_MS") == (FIXTURES / "user.conf").string());
    REQUIRE(config->origins.at("AC_PROFILE") == (FIXTURES / "system.conf").string());
}

TEST_CASE("poll interval is clamped") {
    const auto config = niri_powerctl::loadConfig({FIXTURES / "powerctl_zero.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->pollIntervalMs == 200);
    REQUIRE(config->origins.at("POLL_INTERVAL_MS") == "clamped");
}

TEST_CASE("unknown keys are ignored") {
    const auto config = niri_powerctl::loadConfig({FIXTURES / "powerctl_partial.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->outputName.empty());
}

TEST_CASE("invalid values are reported and keep the default") {
    const auto config = niri_powerctl::loadConfig({FIXTURES / "bad_value.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->acVrr);
    REQUIRE(config->pollIntervalMs == 2000);
    REQUIRE(config->invalidKeys.size() == 2);
}

TEST_CASE("invalid profile values are reported") {
    const auto config = niri_powerctl::loadConfig({FIXTURES / "profile_invalid.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->invalidKeys.size() == 2);
    REQUIRE(config->invalidKeys.at(0) == "AC_PROFILE");
    REQUIRE(config->invalidKeys.at(1) == "BATTERY_PROFILE");
    REQUIRE(config->acProfile == "balanced");
    REQUIRE(config->batteryProfile == "power-saver");
}

TEST_CASE("booleans accept words") {
    const auto config = niri_powerctl::loadConfig({FIXTURES / "booleans.conf"});
    REQUIRE(config.has_value());
    REQUIRE_FALSE(config->acVrr);
    REQUIRE(config->batteryVrr);
    REQUIRE(config->wifiPowerSave);
}

TEST_CASE("sample configuration is valid") {
    const auto config = niri_powerctl::loadConfig({"etc/niri-powerctl.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->unknownKeys.empty());
    REQUIRE(config->invalidKeys.empty());
    REQUIRE(config->batteryProfile == "power-saver");
    REQUIRE(config->trickleCharge == "auto");
}
