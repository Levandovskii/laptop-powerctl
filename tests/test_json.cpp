#include <catch2/catch_test_macros.hpp>

#include "niri-powerctl/json.hpp"

TEST_CASE("json escape handles quotes and control characters") {
    REQUIRE(niri_powerctl::jsonEscape("a\"b\n") == "a\\\"b\\n");
    REQUIRE(niri_powerctl::jsonEscape("back\\slash") == "back\\\\slash");
    REQUIRE(niri_powerctl::jsonEscape("tab\tchar") == "tab\\tchar");
    REQUIRE(niri_powerctl::jsonEscape("plain text") == "plain text");
    REQUIRE(niri_powerctl::jsonEscape("") == "");
}
