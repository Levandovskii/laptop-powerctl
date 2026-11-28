#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <string>
#include <vector>

#include "npowerctl/exec.hpp"

namespace {

int run(std::vector<std::string> args, std::chrono::milliseconds timeout) {
    return npowerctl::runCommand(args, timeout);
}

} // namespace

TEST_CASE("successful command returns zero") {
    REQUIRE(run({"sh", "-c", "exit 0"}, std::chrono::seconds{2}) == 0);
}

TEST_CASE("failed command returns minus one") {
    REQUIRE(run({"sh", "-c", "exit 3"}, std::chrono::seconds{2}) == -1);
}

TEST_CASE("missing binary returns minus one") {
    REQUIRE(run({"npowerctl-definitely-missing"}, std::chrono::seconds{2}) == -1);
}

TEST_CASE("stubborn child is killed") {
    REQUIRE(run({"sh", "-c", "trap '' TERM; sleep 60"}, std::chrono::milliseconds{100}) == -1);
}

TEST_CASE("captured output keeps every line") {
    const std::array<std::string, 3> command{"sh", "-c", "printf 'a\\nb\\n'"};
    const auto output = npowerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text == "a\nb\n");
}

TEST_CASE("captured failure reports the exit status") {
    const std::array<std::string, 3> command{"sh", "-c", "exit 3"};
    const auto output = npowerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->status == 3);
}

TEST_CASE("command exists finds shell") {
    REQUIRE(npowerctl::commandExists("sh"));
    REQUIRE_FALSE(npowerctl::commandExists("npowerctl-definitely-missing"));
}
