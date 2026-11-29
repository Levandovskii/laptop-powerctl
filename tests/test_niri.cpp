#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>
#include <string>

#include "npowerctl/niri.hpp"

namespace {

std::string fixtureText() {
    std::ifstream file{"tests/fixtures/niri_outputs.txt"};
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

}

TEST_CASE("output state is parsed") {
    const auto state = npowerctl::parseOutputs(fixtureText());
    REQUIRE(state.name == "eDP-1");
    REQUIRE(state.modeLine == "2560x1600 @ 165.019 Hz (preferred)");
    REQUIRE(state.mode == "2560x1600@165.019");
    REQUIRE(state.refreshHz.has_value());
    REQUIRE(*state.refreshHz > 165.0);
    REQUIRE(*state.refreshHz < 165.1);
    REQUIRE(state.vrrSupported);
    REQUIRE_FALSE(state.vrrEnabled);
    REQUIRE(state.modes.size() == 2);
    REQUIRE(state.modes.at(0) == "2560x1600@165.019");
    REQUIRE(state.modes.at(1) == "2560x1600@60.008");
}

TEST_CASE("output is selected by name") {
    REQUIRE(npowerctl::parseOutputs(fixtureText(), "eDP-1").name == "eDP-1");
    REQUIRE(npowerctl::parseOutputs(fixtureText(), "HDMI-A-1").name.empty());
}

TEST_CASE("empty text yields empty state") {
    const auto state = npowerctl::parseOutputs("");
    REQUIRE(state.name.empty());
    REQUIRE(state.modeLine.empty());
    REQUIRE(state.modes.empty());
}

TEST_CASE("display defaults pick the fastest and the 60 Hz mode") {
    const auto state = npowerctl::parseOutputs(fixtureText());
    const auto defaults = npowerctl::displayDefaults(state);
    REQUIRE(defaults.has_value());
    REQUIRE(defaults->output == "eDP-1");
    REQUIRE(defaults->acMode == "2560x1600@165.019");
    REQUIRE(defaults->batteryMode == "2560x1600@60.008");
}

TEST_CASE("display defaults need modes") {
    npowerctl::OutputState empty;
    empty.name = "eDP-1";
    REQUIRE_FALSE(npowerctl::displayDefaults(empty).has_value());
}
