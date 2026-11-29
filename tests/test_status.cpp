#include <catch2/catch_test_macros.hpp>

#include "niri-powerctl/niri.hpp"
#include "niri-powerctl/status.hpp"

TEST_CASE("active charge type is read from the bracket") {
    REQUIRE(niri_powerctl::activeChargeType("Fast [Standard] Long_Life") == "Standard");
    REQUIRE(niri_powerctl::activeChargeType("[Long_Life] Fast") == "Long_Life");
    REQUIRE(niri_powerctl::activeChargeType("Standard") == "Standard");
    REQUIRE_FALSE(niri_powerctl::activeChargeType(""));
    REQUIRE_FALSE(niri_powerctl::activeChargeType("Fast [broken"));
}

TEST_CASE("mode is formatted for humans") {
    niri_powerctl::OutputState state;
    state.mode = "2560x1600@165.019";
    state.refreshHz = 165.019;
    REQUIRE(niri_powerctl::formatMode(state) == "2560x1600 @ 165 Hz");

    state.mode = "2560x1600@60.008";
    state.refreshHz = 60.008;
    REQUIRE(niri_powerctl::formatMode(state) == "2560x1600 @ 60 Hz");

    niri_powerctl::OutputState empty;
    empty.modeLine = "2560x1600 @ 60.008 Hz";
    REQUIRE(niri_powerctl::formatMode(empty) == "2560x1600 @ 60.008 Hz");
}
