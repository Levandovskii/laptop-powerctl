#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <filesystem>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include "laptop-powerctl/exec.hpp"

namespace {

int run(std::vector<std::string> args, std::chrono::milliseconds timeout) {
    return laptop_powerctl::runCommand(args, timeout);
}

}

TEST_CASE("successful command returns zero") {
    REQUIRE(run({"sh", "-c", "exit 0"}, std::chrono::seconds{2}) == 0);
}

TEST_CASE("failed command reports its exit status") {
    REQUIRE(run({"sh", "-c", "exit 3"}, std::chrono::seconds{2}) == 3);
    REQUIRE(run({"sh", "-c", "exit 42"}, std::chrono::seconds{2}) == 42);
}

TEST_CASE("signaled command reports 128 plus the signal") {
    REQUIRE(run({"sh", "-c", "kill -TERM $$"}, std::chrono::seconds{2}) == 128 + 15);
}

TEST_CASE("missing binary returns minus one") {
    REQUIRE(run({"laptop-powerctl-definitely-missing"}, std::chrono::seconds{2}) == -1);
}

TEST_CASE("stubborn child is killed") {
    REQUIRE(run({"sh", "-c", "trap '' TERM; sleep 60"}, std::chrono::milliseconds{100}) == -1);
}

TEST_CASE("captured output keeps every line") {
    const std::array<std::string, 3> command{"sh", "-c", "printf 'a\\nb\\n'"};
    const auto output = laptop_powerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text == "a\nb\n");
}

TEST_CASE("captured failure reports the exit status") {
    const std::array<std::string, 3> command{"sh", "-c", "exit 3"};
    const auto output = laptop_powerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->status == 3);
}

TEST_CASE("command status honours the timeout") {
    const auto marker = std::filesystem::temp_directory_path() /
                        ("laptop-powerctl-status-timeout-" + std::to_string(::getpid()));
    std::error_code error;
    std::filesystem::remove(marker, error);
    const std::array<std::string, 3> command{"sh", "-c", "sleep 5; touch " + marker.string()};
    const auto started = std::chrono::steady_clock::now();
    const auto status = laptop_powerctl::runCommandStatus(command, std::chrono::milliseconds{100});
    const auto elapsed = std::chrono::steady_clock::now() - started;
    REQUIRE_FALSE(status.has_value());
    REQUIRE(status.error() == laptop_powerctl::Error::Spawn);
    REQUIRE(elapsed < std::chrono::seconds{4});
    std::this_thread::sleep_for(std::chrono::milliseconds{200});
    REQUIRE_FALSE(std::filesystem::exists(marker));
}

TEST_CASE("captured commands do not inherit stdin") {
    const std::array<std::string, 3> command{"sh", "-c", "cat"};
    const auto output = laptop_powerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.empty());
}

TEST_CASE("captured timeout kills the whole process group") {
    const auto marker = std::filesystem::temp_directory_path() /
                        ("laptop-powerctl-group-timeout-" + std::to_string(::getpid()));
    std::error_code error;
    std::filesystem::remove(marker, error);
    const std::array<std::string, 3> command{
        "sh", "-c", "(sleep 1; touch " + marker.string() + ") & wait"};
    const auto output = laptop_powerctl::runCaptured(command, std::chrono::milliseconds{100});
    REQUIRE_FALSE(output.has_value());
    std::this_thread::sleep_for(std::chrono::milliseconds{1200});
    REQUIRE_FALSE(std::filesystem::exists(marker));
}

TEST_CASE("command exists finds shell") {
    REQUIRE(laptop_powerctl::commandExists("sh"));
    REQUIRE_FALSE(laptop_powerctl::commandExists("laptop-powerctl-definitely-missing"));
}

TEST_CASE("captured command honours the timeout") {
    const std::array<std::string, 3> command{"sh", "-c", "sleep 5"};
    const auto started = std::chrono::steady_clock::now();
    const auto output = laptop_powerctl::runCaptured(command, std::chrono::milliseconds{100});
    const auto elapsed = std::chrono::steady_clock::now() - started;
    REQUIRE_FALSE(output.has_value());
    REQUIRE(output.error() == laptop_powerctl::Error::Spawn);
    REQUIRE(elapsed < std::chrono::seconds{4});
}
