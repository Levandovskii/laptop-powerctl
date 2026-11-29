#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <string>
#include <vector>

#include "niri-powerctl/display.hpp"

namespace {

niri_powerctl::ResolvedDisplay defaults() {
    return {"eDP-1", "2560x1600@165.019", "2560x1600@60.008"};
}

}

TEST_CASE("mode args per source") {
    REQUIRE(niri_powerctl::modeArgs(defaults(), niri_powerctl::PowerSource::Battery) ==
            std::vector<std::string>{"niri", "msg", "output", "eDP-1", "mode", "2560x1600@60.008"});
    REQUIRE(
        niri_powerctl::modeArgs(defaults(), niri_powerctl::PowerSource::Ac) ==
        std::vector<std::string>{"niri", "msg", "output", "eDP-1", "mode", "2560x1600@165.019"});
}

TEST_CASE("vrr args per source") {
    REQUIRE(niri_powerctl::vrrArgs("eDP-1", true).back() == "on");
    REQUIRE(niri_powerctl::vrrArgs("eDP-1", false).back() == "off");
}

TEST_CASE("explicit config is resolved without niri") {
    unsetenv("NIRI_SOCKET");
    niri_powerctl::Config config;
    config.outputName = "HDMI-A-1";
    config.acMode = "1920x1080@144.000";
    config.batteryMode = "1920x1080@60.000";
    const auto resolved = niri_powerctl::resolveDisplay(config);
    REQUIRE(resolved.has_value());
    REQUIRE(resolved->output == "HDMI-A-1");
    REQUIRE(resolved->batteryMode == "1920x1080@60.000");
}

TEST_CASE("display without niri is unsupported") {
    unsetenv("NIRI_SOCKET");
    const niri_powerctl::Config config = niri_powerctl::loadConfig({}).value();
    REQUIRE_FALSE(niri_powerctl::applyDisplay(config, niri_powerctl::PowerSource::Battery, true));
    REQUIRE(
        niri_powerctl::applyDisplay(config, niri_powerctl::PowerSource::Battery, true).error() ==
        niri_powerctl::Error::Unsupported);
    REQUIRE_FALSE(niri_powerctl::setRefresh(config, 60.0, true));
    REQUIRE_FALSE(niri_powerctl::setVrr(config, false, true));
    REQUIRE_FALSE(niri_powerctl::resolveDisplay(config).has_value());
}
