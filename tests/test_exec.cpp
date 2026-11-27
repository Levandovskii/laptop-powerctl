#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>
#include <vector>

#include "powerctl/exec.hpp"

namespace {

int run(std::vector<std::string> args, std::chrono::milliseconds timeout) {
    return powerctl::runCommand(args, timeout);
}

} // namespace

TEST_CASE("successful command returns zero") {
    REQUIRE(run({"sh", "-c", "exit 0"}, std::chrono::seconds{2}) == 0);
}

TEST_CASE("failed command returns minus one") {
    REQUIRE(run({"sh", "-c", "exit 3"}, std::chrono::seconds{2}) == -1);
}

TEST_CASE("missing binary returns minus one") {
    REQUIRE(run({"powerctl-definitely-missing"}, std::chrono::seconds{2}) == -1);
}

TEST_CASE("stubborn child is killed") {
    REQUIRE(run({"sh", "-c", "trap '' TERM; sleep 60"}, std::chrono::milliseconds{100}) == -1);
}

TEST_CASE("capture line trims output") {
    const auto value = powerctl::captureLine("printf 'value\\n'");
    REQUIRE(value.has_value());
    REQUIRE(*value == "value");
}

TEST_CASE("capture output keeps every line") {
    const auto value = powerctl::captureOutput("printf 'a\\nb\\n'");
    REQUIRE(value.has_value());
    REQUIRE(*value == "a\nb\n");
}

TEST_CASE("command exists finds shell") {
    REQUIRE(powerctl::commandExists("sh"));
    REQUIRE_FALSE(powerctl::commandExists("powerctl-definitely-missing"));
}
