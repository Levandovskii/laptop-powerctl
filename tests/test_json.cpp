#include <catch2/catch_test_macros.hpp>

#include <string>

#include "niri-powerctl/json.hpp"

TEST_CASE("control bytes are escaped as json unicode") {
    REQUIRE(niri_powerctl::jsonEscape(std::string{"\x01\x1f"}) == "\\u0001\\u001f");
    REQUIRE(niri_powerctl::jsonEscape(std::string{"\0", 1}) == "\\u0000");
    REQUIRE(niri_powerctl::jsonEscape("bell\x07") == "bell\\u0007");
}

TEST_CASE("json escape handles quotes and control characters") {
    REQUIRE(niri_powerctl::jsonEscape("a\"b\n") == "a\\\"b\\n");
    REQUIRE(niri_powerctl::jsonEscape("back\\slash") == "back\\\\slash");
    REQUIRE(niri_powerctl::jsonEscape("tab\tchar") == "tab\\tchar");
    REQUIRE(niri_powerctl::jsonEscape("plain text") == "plain text");
    REQUIRE(niri_powerctl::jsonEscape("") == "");
}
