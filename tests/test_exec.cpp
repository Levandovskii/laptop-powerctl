#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include "laptop-powerctl/exec.hpp"

namespace {

volatile sig_atomic_t gRacePid{0};
volatile sig_atomic_t gRaceRecorded{0};
volatile sig_atomic_t gRaceHandled{0};
volatile sig_atomic_t gSpawnCallbackCalled{0};
volatile sig_atomic_t gStartedPid{0};
volatile sig_atomic_t gFinishedPid{0};
volatile sig_atomic_t gFinishedGroup{0};

void captureStarted(pid_t pid, bool) {
    gStartedPid = static_cast<sig_atomic_t>(pid);
}

void captureFinished(pid_t pid, bool ownGroup) {
    gFinishedPid = static_cast<sig_atomic_t>(pid);
    gFinishedGroup = ownGroup ? 1 : 0;
}

void raceTermHandler(int) {
    gRaceHandled = 1;
    const auto pid = static_cast<pid_t>(gRacePid);
    if (pid > 0)
        ::kill(pid, SIGTERM);
}

void raceStarted(pid_t pid, bool) {
    ::kill(::getpid(), SIGTERM);
    gRacePid = static_cast<sig_atomic_t>(pid);
    gRaceRecorded = 1;
}

void failedSpawnStarted(pid_t, bool) {
    gSpawnCallbackCalled = 1;
}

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
    if (std::getenv("LAPTOP_POWERCTL_UNDER_VALGRIND") != nullptr)
        SKIP("posix_spawnp missing-binary behavior differs under valgrind");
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
    REQUIRE_FALSE(output->truncated);
    REQUIRE(output->text == "a\nb\n");
}

TEST_CASE("captured output can be bounded while still draining the pipe") {
    const std::array<std::string, 3> command{"sh", "-c", "yes x | head -c 200000"};
    laptop_powerctl::SpawnOptions options;
    options.ownProcessGroup = true;
    options.maxOutputBytes = 100;
    const auto output = laptop_powerctl::runCaptured(command, std::chrono::seconds{5}, options);
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->truncated);
    REQUIRE(output->text.size() == 100);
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
    REQUIRE(output.error() == laptop_powerctl::Error::Timeout);
    REQUIRE(elapsed < std::chrono::seconds{4});
}

TEST_CASE("pending termination arrives after the child callback") {
    struct sigaction action{};
    action.sa_handler = raceTermHandler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;
    struct sigaction previous{};
    REQUIRE(sigaction(SIGTERM, &action, &previous) == 0);
    sigset_t empty{};
    sigemptyset(&empty);
    sigset_t previousMask{};
    REQUIRE(sigprocmask(SIG_SETMASK, &empty, &previousMask) == 0);
    gRacePid = 0;
    gRaceRecorded = 0;
    gRaceHandled = 0;
    const std::array<std::string, 3> command{"sh", "-c", "sleep 5"};
    const auto status = laptop_powerctl::runCommandStatus(command, {}, raceStarted);
    const auto pid = static_cast<pid_t>(gRacePid);
    const bool recorded = gRaceRecorded != 0;
    const bool handled = gRaceHandled != 0;
    sigprocmask(SIG_SETMASK, &previousMask, nullptr);
    sigaction(SIGTERM, &previous, nullptr);
    REQUIRE(status.has_value());
    REQUIRE(*status == 128 + SIGTERM);
    REQUIRE(recorded);
    REQUIRE(handled);
    REQUIRE(pid > 0);
    REQUIRE(::kill(pid, 0) == -1);
    REQUIRE(errno == ESRCH);
}

TEST_CASE("finished callback receives the spawned pid after reaping") {
    gStartedPid = 0;
    gFinishedPid = 0;
    gFinishedGroup = 1;
    const std::array<std::string, 3> command{"sh", "-c", "exit 4"};
    const auto result =
        laptop_powerctl::runCommandStatus(command, {}, captureStarted, captureFinished);
    REQUIRE(result.has_value());
    REQUIRE(*result == 4);
    REQUIRE(gStartedPid > 0);
    REQUIRE(gFinishedPid == gStartedPid);
    REQUIRE(gFinishedGroup == 0);
    REQUIRE(::kill(static_cast<pid_t>(gFinishedPid), 0) == -1);
    REQUIRE(errno == ESRCH);
}

TEST_CASE("finished callback runs after a timed out child is killed") {
    gStartedPid = 0;
    gFinishedPid = 0;
    gFinishedGroup = 0;
    const std::array<std::string, 3> command{"sh", "-c", "sleep 5"};
    const auto result = laptop_powerctl::runCommandStatus(
        command, std::chrono::milliseconds{100}, captureStarted, captureFinished);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(gStartedPid > 0);
    REQUIRE(gFinishedPid == gStartedPid);
    REQUIRE(gFinishedGroup == 1);
    REQUIRE(::kill(static_cast<pid_t>(gFinishedPid), 0) == -1);
    REQUIRE(errno == ESRCH);
}

TEST_CASE("failed status spawn restores the signal mask") {
    if (std::getenv("LAPTOP_POWERCTL_UNDER_VALGRIND") != nullptr)
        SKIP("posix_spawnp behavior differs under valgrind");
    sigset_t empty{};
    sigemptyset(&empty);
    sigset_t previousMask{};
    REQUIRE(sigprocmask(SIG_SETMASK, &empty, &previousMask) == 0);
    gSpawnCallbackCalled = 0;
    const std::array<std::string, 1> command{"laptop-powerctl-definitely-missing"};
    const auto status = laptop_powerctl::runCommandStatus(command, {}, failedSpawnStarted);
    sigset_t current{};
    REQUIRE(sigprocmask(SIG_BLOCK, &empty, &current) == 0);
    sigprocmask(SIG_SETMASK, &previousMask, nullptr);
    REQUIRE_FALSE(status.has_value());
    REQUIRE(status.error() == laptop_powerctl::Error::Spawn);
    REQUIRE(gSpawnCallbackCalled == 0);
    REQUIRE(sigismember(&current, SIGINT) == 0);
    REQUIRE(sigismember(&current, SIGTERM) == 0);
}
