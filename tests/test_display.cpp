#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <string>
#include <vector>

#include "powerctl/display.hpp"

namespace {

const powerctl::Config& defaults() {
    static const auto config = powerctl::loadConfig({}).value();
    return config;
}

}

TEST_CASE("mode args per source") {
    REQUIRE(powerctl::modeArgs(defaults(), powerctl::PowerSource::Battery) ==
            std::vector<std::string>{"niri", "msg", "output", "eDP-1", "mode",
                                     "2560x1600@60.008"});
    REQUIRE(powerctl::modeArgs(defaults(), powerctl::PowerSource::Ac) ==
            std::vector<std::string>{"niri", "msg", "output", "eDP-1", "mode",
                                     "2560x1600@165.019"});
}

TEST_CASE("vrr args per source") {
    REQUIRE(powerctl::vrrArgs(defaults(), powerctl::PowerSource::Ac).back() == "on");
    REQUIRE(powerctl::vrrArgs(defaults(), powerctl::PowerSource::Battery).back() == "off");
}

TEST_CASE("display without niri is unsupported") {
    unsetenv("NIRI_SOCKET");
    REQUIRE_FALSE(powerctl::applyDisplay(defaults(), powerctl::PowerSource::Battery, true));
    REQUIRE(powerctl::applyDisplay(defaults(), powerctl::PowerSource::Battery, true).error() ==
            powerctl::Error::Unsupported);
    REQUIRE_FALSE(powerctl::setRefresh(defaults(), 60.0, true));
    REQUIRE_FALSE(powerctl::setVrr(defaults(), false, true));
}
