#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <string>
#include <vector>

#include "npowerctl/display.hpp"

namespace {

npowerctl::ResolvedDisplay defaults() {
    return {"eDP-1", "2560x1600@165.019", "2560x1600@60.008"};
}

}

TEST_CASE("mode args per source") {
    REQUIRE(npowerctl::modeArgs(defaults(), npowerctl::PowerSource::Battery) ==
            std::vector<std::string>{"niri", "msg", "output", "eDP-1", "mode", "2560x1600@60.008"});
    REQUIRE(
        npowerctl::modeArgs(defaults(), npowerctl::PowerSource::Ac) ==
        std::vector<std::string>{"niri", "msg", "output", "eDP-1", "mode", "2560x1600@165.019"});
}

TEST_CASE("vrr args per source") {
    REQUIRE(npowerctl::vrrArgs("eDP-1", true).back() == "on");
    REQUIRE(npowerctl::vrrArgs("eDP-1", false).back() == "off");
}

TEST_CASE("explicit config is resolved without niri") {
    unsetenv("NIRI_SOCKET");
    npowerctl::Config config;
    config.outputName = "HDMI-A-1";
    config.acMode = "1920x1080@144.000";
    config.batteryMode = "1920x1080@60.000";
    const auto resolved = npowerctl::resolveDisplay(config);
    REQUIRE(resolved.has_value());
    REQUIRE(resolved->output == "HDMI-A-1");
    REQUIRE(resolved->batteryMode == "1920x1080@60.000");
}

TEST_CASE("display without niri is unsupported") {
    unsetenv("NIRI_SOCKET");
    const npowerctl::Config config = npowerctl::loadConfig({}).value();
    REQUIRE_FALSE(npowerctl::applyDisplay(config, npowerctl::PowerSource::Battery, true));
    REQUIRE(npowerctl::applyDisplay(config, npowerctl::PowerSource::Battery, true).error() ==
            npowerctl::Error::Unsupported);
    REQUIRE_FALSE(npowerctl::setRefresh(config, 60.0, true));
    REQUIRE_FALSE(npowerctl::setVrr(config, false, true));
    REQUIRE_FALSE(npowerctl::resolveDisplay(config).has_value());
}
