#include <catch2/catch_test_macros.hpp>

#include "npowerctl/json.hpp"

TEST_CASE("json escape handles quotes and control characters") {
    REQUIRE(npowerctl::jsonEscape("a\"b\n") == "a\\\"b\\n");
    REQUIRE(npowerctl::jsonEscape("back\\slash") == "back\\\\slash");
    REQUIRE(npowerctl::jsonEscape("tab\tchar") == "tab\\tchar");
    REQUIRE(npowerctl::jsonEscape("plain text") == "plain text");
    REQUIRE(npowerctl::jsonEscape("") == "");
}
