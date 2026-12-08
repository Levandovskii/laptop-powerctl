#include <catch2/catch_test_macros.hpp>

#include <cstdlib>

#include "laptop-powerctl/color.hpp"

TEST_CASE("color mode parsing") {
    REQUIRE(laptop_powerctl::parseColorMode("auto") == laptop_powerctl::ColorMode::Auto);
    REQUIRE(laptop_powerctl::parseColorMode("always") == laptop_powerctl::ColorMode::Always);
    REQUIRE(laptop_powerctl::parseColorMode("never") == laptop_powerctl::ColorMode::Never);
    REQUIRE_FALSE(laptop_powerctl::parseColorMode("sometimes").has_value());
}

TEST_CASE("paint honours the enabled switch") {
    laptop_powerctl::initColor(laptop_powerctl::ColorMode::Always, true, true);
    REQUIRE(laptop_powerctl::paintOut("x", laptop_powerctl::COLOR_GREEN) == "\x1b[32mx\x1b[0m");
    laptop_powerctl::initColor(laptop_powerctl::ColorMode::Never, true, true);
    REQUIRE(laptop_powerctl::paintOut("x", laptop_powerctl::COLOR_GREEN) == "x");
}

TEST_CASE("auto mode needs a terminal and respects NO_COLOR") {
    unsetenv("NO_COLOR");
    laptop_powerctl::initColor(laptop_powerctl::ColorMode::Auto, true, false);
    REQUIRE(laptop_powerctl::stdoutColorEnabled());
    REQUIRE_FALSE(laptop_powerctl::stderrColorEnabled());

    setenv("NO_COLOR", "1", 1);
    laptop_powerctl::initColor(laptop_powerctl::ColorMode::Auto, true, true);
    REQUIRE_FALSE(laptop_powerctl::stdoutColorEnabled());
    unsetenv("NO_COLOR");

    laptop_powerctl::initColor(laptop_powerctl::ColorMode::Never, false, false);
}

TEST_CASE("markers fall back to ascii on a dumb terminal") {
    const char* saved = std::getenv("TERM");
    const std::string savedTerm = saved != nullptr ? saved : "";
    setenv("TERM", "dumb", 1);
    laptop_powerctl::initColor(laptop_powerctl::ColorMode::Never, false, false);
    REQUIRE(laptop_powerctl::markerOn() == "*");
    REQUIRE(laptop_powerctl::markerOff() == "o");
    if (savedTerm.empty())
        unsetenv("TERM");
    else
        setenv("TERM", savedTerm.c_str(), 1);
    laptop_powerctl::initColor(laptop_powerctl::ColorMode::Never, false, false);
}
