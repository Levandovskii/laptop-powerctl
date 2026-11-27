#include <catch2/catch_test_macros.hpp>

#include "powerctl/json.hpp"

TEST_CASE("json escape handles quotes and control characters") {
    REQUIRE(powerctl::jsonEscape("a\"b\n") == "a\\\"b\\n");
    REQUIRE(powerctl::jsonEscape("back\\slash") == "back\\\\slash");
    REQUIRE(powerctl::jsonEscape("tab\tchar") == "tab\\tchar");
    REQUIRE(powerctl::jsonEscape("plain text") == "plain text");
    REQUIRE(powerctl::jsonEscape("") == "");
}
