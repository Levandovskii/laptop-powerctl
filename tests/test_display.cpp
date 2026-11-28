#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <string>
#include <vector>

#include "npowerctl/display.hpp"

namespace {

const npowerctl::Config& defaults() {
    static const auto config = npowerctl::loadConfig({}).value();
    return config;
}

}

TEST_CASE("mode args per source") {
    REQUIRE(npowerctl::modeArgs(defaults(), npowerctl::PowerSource::Battery) ==
            std::vector<std::string>{"niri", "msg", "output", "eDP-1", "mode",
                                     "2560x1600@60.008"});
    REQUIRE(npowerctl::modeArgs(defaults(), npowerctl::PowerSource::Ac) ==
            std::vector<std::string>{"niri", "msg", "output", "eDP-1", "mode",
                                     "2560x1600@165.019"});
}

TEST_CASE("vrr args per source") {
    REQUIRE(npowerctl::vrrArgs(defaults(), npowerctl::PowerSource::Ac).back() == "on");
    REQUIRE(npowerctl::vrrArgs(defaults(), npowerctl::PowerSource::Battery).back() == "off");
}

TEST_CASE("display without niri is unsupported") {
    unsetenv("NIRI_SOCKET");
    REQUIRE_FALSE(npowerctl::applyDisplay(defaults(), npowerctl::PowerSource::Battery, true));
    REQUIRE(npowerctl::applyDisplay(defaults(), npowerctl::PowerSource::Battery, true).error() ==
            npowerctl::Error::Unsupported);
    REQUIRE_FALSE(npowerctl::setRefresh(defaults(), 60.0, true));
    REQUIRE_FALSE(npowerctl::setVrr(defaults(), false, true));
}
