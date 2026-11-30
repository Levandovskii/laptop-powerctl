#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>
#include <string>

#include "niri-powerctl/niri.hpp"

namespace {

std::string fixtureText() {
    std::ifstream file{"tests/fixtures/niri_outputs.txt"};
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

}

TEST_CASE("output state is parsed") {
    const auto state = niri_powerctl::parseOutputs(fixtureText());
    REQUIRE(state.name == "eDP-1");
    REQUIRE(state.modeLine == "1920x1080 @ 144.000 Hz (preferred)");
    REQUIRE(state.mode == "1920x1080@144.000");
    REQUIRE(state.refreshHz.has_value());
    REQUIRE(*state.refreshHz >= 144.0);
    REQUIRE(*state.refreshHz < 144.1);
    REQUIRE(state.vrrSupported);
    REQUIRE_FALSE(state.vrrEnabled);
    REQUIRE(state.modes.size() == 2);
    REQUIRE(state.modes.at(0) == "1920x1080@144.000");
    REQUIRE(state.modes.at(1) == "1920x1080@60.000");
}

TEST_CASE("output is selected by name") {
    REQUIRE(niri_powerctl::parseOutputs(fixtureText(), "eDP-1").name == "eDP-1");
    REQUIRE(niri_powerctl::parseOutputs(fixtureText(), "HDMI-A-1").name.empty());
}

TEST_CASE("output names match exactly, not as substrings") {
    std::ifstream file{"tests/fixtures/niri_outputs_prefix.txt"};
    std::ostringstream buffer;
    buffer << file.rdbuf();
    const std::string text = buffer.str();
    const auto edp1 = niri_powerctl::parseOutputs(text, "eDP-1");
    REQUIRE(edp1.name == "eDP-1");
    REQUIRE(edp1.mode == "1920x1080@144.000");
    REQUIRE(niri_powerctl::parseOutputs(text, "eDP-10").name == "eDP-10");
}

TEST_CASE("empty text yields empty state") {
    const auto state = niri_powerctl::parseOutputs("");
    REQUIRE(state.name.empty());
    REQUIRE(state.modeLine.empty());
    REQUIRE(state.modes.empty());
}

TEST_CASE("display defaults pick the fastest and the 60 Hz mode") {
    const auto state = niri_powerctl::parseOutputs(fixtureText());
    const auto defaults = niri_powerctl::displayDefaults(state);
    REQUIRE(defaults.has_value());
    REQUIRE(defaults->output == "eDP-1");
    REQUIRE(defaults->acMode == "1920x1080@144.000");
    REQUIRE(defaults->batteryMode == "1920x1080@60.000");
}

TEST_CASE("display defaults need modes") {
    niri_powerctl::OutputState empty;
    empty.name = "eDP-1";
    REQUIRE_FALSE(niri_powerctl::displayDefaults(empty).has_value());
}
