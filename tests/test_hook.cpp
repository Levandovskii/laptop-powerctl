#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>
#include <string_view>

#include "laptop-powerctl/hook.hpp"

namespace {

constexpr auto TIMEOUT = std::chrono::seconds{5};

}

TEST_CASE("an empty hook command is a no-op") {
    const auto result = laptop_powerctl::runHook("", TIMEOUT);
    REQUIRE(result.status == 0);
    REQUIRE_FALSE(result.timedOut);
    REQUIRE(result.output.empty());
}

TEST_CASE("a hook captures standard output") {
    const auto result = laptop_powerctl::runHook("echo hi", TIMEOUT);
    REQUIRE(result.status == 0);
    REQUIRE_FALSE(result.timedOut);
    REQUIRE(result.output == "hi\n");
}

TEST_CASE("a failing hook reports its exit status") {
    const auto result = laptop_powerctl::runHook("exit 3", TIMEOUT);
    REQUIRE(result.status == 3);
    REQUIRE_FALSE(result.timedOut);
}

TEST_CASE("a hook that runs too long is a timeout") {
    const auto result = laptop_powerctl::runHook("sleep 5", std::chrono::milliseconds{100});
    REQUIRE(result.timedOut);
    REQUIRE(result.status == -1);
}

TEST_CASE("a hook captures standard error") {
    const auto result = laptop_powerctl::runHook("echo boom >&2", TIMEOUT);
    REQUIRE(result.status == 0);
    REQUIRE(result.output.find("boom") != std::string::npos);
}

TEST_CASE("hooks do not run as root") {
    REQUIRE_FALSE(laptop_powerctl::hookRunsAsUser(0));
    REQUIRE(laptop_powerctl::hookRunsAsUser(1000));
    REQUIRE(laptop_powerctl::hookRunsAsUser(65534));
}

TEST_CASE("captured output is capped") {
    const std::string large(5000, 'x');
    const auto capped = laptop_powerctl::capHookOutput(large, 4096);
    REQUIRE(capped.size() == 4096 + laptop_powerctl::HOOK_TRUNCATED_MARKER.size() + 1);
    REQUIRE(capped.starts_with(std::string(4096, 'x')));
    REQUIRE(capped.ends_with(std::string{laptop_powerctl::HOOK_TRUNCATED_MARKER} + "\n"));

    const std::string small = "short\n";
    REQUIRE(laptop_powerctl::capHookOutput(small, 4096) == small);
}
