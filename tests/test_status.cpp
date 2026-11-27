#include <catch2/catch_test_macros.hpp>

#include "powerctl/niri.hpp"
#include "powerctl/status.hpp"

TEST_CASE("active charge type is read from the bracket") {
    REQUIRE(powerctl::activeChargeType("Fast [Standard] Long_Life") == "Standard");
    REQUIRE(powerctl::activeChargeType("[Long_Life] Fast") == "Long_Life");
    REQUIRE(powerctl::activeChargeType("Standard") == "Standard");
    REQUIRE_FALSE(powerctl::activeChargeType(""));
    REQUIRE_FALSE(powerctl::activeChargeType("Fast [broken"));
}

TEST_CASE("mode is formatted for humans") {
    powerctl::OutputState state;
    state.mode = "2560x1600@165.019";
    state.refreshHz = 165.019;
    REQUIRE(powerctl::formatMode(state) == "2560x1600 @ 165 Hz");

    state.mode = "2560x1600@60.008";
    state.refreshHz = 60.008;
    REQUIRE(powerctl::formatMode(state) == "2560x1600 @ 60 Hz");

    powerctl::OutputState empty;
    empty.modeLine = "2560x1600 @ 60.008 Hz";
    REQUIRE(powerctl::formatMode(empty) == "2560x1600 @ 60.008 Hz");
}
