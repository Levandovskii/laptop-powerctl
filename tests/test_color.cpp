#include <catch2/catch_test_macros.hpp>

#include <cstdlib>

#include "powerctl/color.hpp"

TEST_CASE("color mode parsing") {
    REQUIRE(powerctl::parseColorMode("auto") == powerctl::ColorMode::Auto);
    REQUIRE(powerctl::parseColorMode("always") == powerctl::ColorMode::Always);
    REQUIRE(powerctl::parseColorMode("never") == powerctl::ColorMode::Never);
    REQUIRE_FALSE(powerctl::parseColorMode("sometimes").has_value());
}

TEST_CASE("paint honours the enabled switch") {
    powerctl::initColor(powerctl::ColorMode::Always, true, true);
    REQUIRE(powerctl::paintOut("x", powerctl::COLOR_GREEN) == "\x1b[32mx\x1b[0m");
    powerctl::initColor(powerctl::ColorMode::Never, true, true);
    REQUIRE(powerctl::paintOut("x", powerctl::COLOR_GREEN) == "x");
}

TEST_CASE("auto mode needs a terminal and respects NO_COLOR") {
    unsetenv("NO_COLOR");
    powerctl::initColor(powerctl::ColorMode::Auto, true, false);
    REQUIRE(powerctl::stdoutColorEnabled());
    REQUIRE_FALSE(powerctl::stderrColorEnabled());

    setenv("NO_COLOR", "1", 1);
    powerctl::initColor(powerctl::ColorMode::Auto, true, true);
    REQUIRE_FALSE(powerctl::stdoutColorEnabled());
    unsetenv("NO_COLOR");

    powerctl::initColor(powerctl::ColorMode::Never, false, false);
}

TEST_CASE("markers fall back to ascii on a dumb terminal") {
    const char* saved = std::getenv("TERM");
    const std::string savedTerm = saved != nullptr ? saved : "";
    setenv("TERM", "dumb", 1);
    powerctl::initColor(powerctl::ColorMode::Never, false, false);
    REQUIRE(powerctl::markerOn() == "*");
    REQUIRE(powerctl::markerOff() == "o");
    if (savedTerm.empty())
        unsetenv("TERM");
    else
        setenv("TERM", savedTerm.c_str(), 1);
    powerctl::initColor(powerctl::ColorMode::Never, false, false);
}
