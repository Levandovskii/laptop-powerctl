#include <catch2/catch_test_macros.hpp>

#include "npowerctl/niri.hpp"
#include "npowerctl/status.hpp"

TEST_CASE("active charge type is read from the bracket") {
    REQUIRE(npowerctl::activeChargeType("Fast [Standard] Long_Life") == "Standard");
    REQUIRE(npowerctl::activeChargeType("[Long_Life] Fast") == "Long_Life");
    REQUIRE(npowerctl::activeChargeType("Standard") == "Standard");
    REQUIRE_FALSE(npowerctl::activeChargeType(""));
    REQUIRE_FALSE(npowerctl::activeChargeType("Fast [broken"));
}

TEST_CASE("mode is formatted for humans") {
    npowerctl::OutputState state;
    state.mode = "2560x1600@165.019";
    state.refreshHz = 165.019;
    REQUIRE(npowerctl::formatMode(state) == "2560x1600 @ 165 Hz");

    state.mode = "2560x1600@60.008";
    state.refreshHz = 60.008;
    REQUIRE(npowerctl::formatMode(state) == "2560x1600 @ 60 Hz");

    npowerctl::OutputState empty;
    empty.modeLine = "2560x1600 @ 60.008 Hz";
    REQUIRE(npowerctl::formatMode(empty) == "2560x1600 @ 60.008 Hz");
}
