#include <catch2/catch_test_macros.hpp>

#include <cstdlib>

#include "niri-powerctl/color.hpp"

TEST_CASE("color mode parsing") {
    REQUIRE(niri_powerctl::parseColorMode("auto") == niri_powerctl::ColorMode::Auto);
    REQUIRE(niri_powerctl::parseColorMode("always") == niri_powerctl::ColorMode::Always);
    REQUIRE(niri_powerctl::parseColorMode("never") == niri_powerctl::ColorMode::Never);
    REQUIRE_FALSE(niri_powerctl::parseColorMode("sometimes").has_value());
}

TEST_CASE("paint honours the enabled switch") {
    niri_powerctl::initColor(niri_powerctl::ColorMode::Always, true, true);
    REQUIRE(niri_powerctl::paintOut("x", niri_powerctl::COLOR_GREEN) == "\x1b[32mx\x1b[0m");
    niri_powerctl::initColor(niri_powerctl::ColorMode::Never, true, true);
    REQUIRE(niri_powerctl::paintOut("x", niri_powerctl::COLOR_GREEN) == "x");
}

TEST_CASE("auto mode needs a terminal and respects NO_COLOR") {
    unsetenv("NO_COLOR");
    niri_powerctl::initColor(niri_powerctl::ColorMode::Auto, true, false);
    REQUIRE(niri_powerctl::stdoutColorEnabled());
    REQUIRE_FALSE(niri_powerctl::stderrColorEnabled());

    setenv("NO_COLOR", "1", 1);
    niri_powerctl::initColor(niri_powerctl::ColorMode::Auto, true, true);
    REQUIRE_FALSE(niri_powerctl::stdoutColorEnabled());
    unsetenv("NO_COLOR");

    niri_powerctl::initColor(niri_powerctl::ColorMode::Never, false, false);
}

TEST_CASE("markers fall back to ascii on a dumb terminal") {
    const char* saved = std::getenv("TERM");
    const std::string savedTerm = saved != nullptr ? saved : "";
    setenv("TERM", "dumb", 1);
    niri_powerctl::initColor(niri_powerctl::ColorMode::Never, false, false);
    REQUIRE(niri_powerctl::markerOn() == "*");
    REQUIRE(niri_powerctl::markerOff() == "o");
    if (savedTerm.empty())
        unsetenv("TERM");
    else
        setenv("TERM", savedTerm.c_str(), 1);
    niri_powerctl::initColor(niri_powerctl::ColorMode::Never, false, false);
}
