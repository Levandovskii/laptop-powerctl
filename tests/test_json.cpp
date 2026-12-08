#include <catch2/catch_test_macros.hpp>

#include <string>

#include "laptop-powerctl/json.hpp"

TEST_CASE("control bytes are escaped as json unicode") {
    REQUIRE(laptop_powerctl::jsonEscape(std::string{"\x01\x1f"}) == "\\u0001\\u001f");
    REQUIRE(laptop_powerctl::jsonEscape(std::string{"\0", 1}) == "\\u0000");
    REQUIRE(laptop_powerctl::jsonEscape("bell\x07") == "bell\\u0007");
}

TEST_CASE("json escape handles quotes and control characters") {
    REQUIRE(laptop_powerctl::jsonEscape("a\"b\n") == "a\\\"b\\n");
    REQUIRE(laptop_powerctl::jsonEscape("back\\slash") == "back\\\\slash");
    REQUIRE(laptop_powerctl::jsonEscape("tab\tchar") == "tab\\tchar");
    REQUIRE(laptop_powerctl::jsonEscape("plain text") == "plain text");
    REQUIRE(laptop_powerctl::jsonEscape("") == "");
}
