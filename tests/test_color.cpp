#include <catch2/catch_test_macros.hpp>

#include <cstdlib>

#include "npowerctl/color.hpp"

TEST_CASE("color mode parsing") {
    REQUIRE(npowerctl::parseColorMode("auto") == npowerctl::ColorMode::Auto);
    REQUIRE(npowerctl::parseColorMode("always") == npowerctl::ColorMode::Always);
    REQUIRE(npowerctl::parseColorMode("never") == npowerctl::ColorMode::Never);
    REQUIRE_FALSE(npowerctl::parseColorMode("sometimes").has_value());
}

TEST_CASE("paint honours the enabled switch") {
    npowerctl::initColor(npowerctl::ColorMode::Always, true, true);
    REQUIRE(npowerctl::paintOut("x", npowerctl::COLOR_GREEN) == "\x1b[32mx\x1b[0m");
    npowerctl::initColor(npowerctl::ColorMode::Never, true, true);
    REQUIRE(npowerctl::paintOut("x", npowerctl::COLOR_GREEN) == "x");
}

TEST_CASE("auto mode needs a terminal and respects NO_COLOR") {
    unsetenv("NO_COLOR");
    npowerctl::initColor(npowerctl::ColorMode::Auto, true, false);
    REQUIRE(npowerctl::stdoutColorEnabled());
    REQUIRE_FALSE(npowerctl::stderrColorEnabled());

    setenv("NO_COLOR", "1", 1);
    npowerctl::initColor(npowerctl::ColorMode::Auto, true, true);
    REQUIRE_FALSE(npowerctl::stdoutColorEnabled());
    unsetenv("NO_COLOR");

    npowerctl::initColor(npowerctl::ColorMode::Never, false, false);
}

TEST_CASE("markers fall back to ascii on a dumb terminal") {
    const char* saved = std::getenv("TERM");
    const std::string savedTerm = saved != nullptr ? saved : "";
    setenv("TERM", "dumb", 1);
    npowerctl::initColor(npowerctl::ColorMode::Never, false, false);
    REQUIRE(npowerctl::markerOn() == "*");
    REQUIRE(npowerctl::markerOff() == "o");
    if (savedTerm.empty())
        unsetenv("TERM");
    else
        setenv("TERM", savedTerm.c_str(), 1);
    npowerctl::initColor(npowerctl::ColorMode::Never, false, false);
}
