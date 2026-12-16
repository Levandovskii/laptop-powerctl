#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include "laptop-powerctl/hook.hpp"

namespace {

constexpr uid_t TEST_UID = 1000;

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        const std::string pattern{
            (std::filesystem::temp_directory_path() / "laptop-powerctl-hooks-XXXXXX").string()};
        std::vector<char> buffer{pattern.begin(), pattern.end()};
        buffer.push_back('\0');
        if (::mkdtemp(buffer.data()) == nullptr)
            throw std::runtime_error{"mkdtemp failed"};
        path = std::filesystem::path{buffer.data()};
    }

    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

struct EnvGuard {
    std::string name;
    bool hadValue{false};
    std::string saved;

    EnvGuard(std::string variable, std::string value) : name{std::move(variable)} {
        if (const char* current = std::getenv(name.c_str()); current != nullptr) {
            hadValue = true;
            saved = current;
        }
        setenv(name.c_str(), value.c_str(), 1);
    }

    ~EnvGuard() {
        if (hadValue)
            setenv(name.c_str(), saved.c_str(), 1);
        else
            unsetenv(name.c_str());
    }

    EnvGuard(const EnvGuard&) = delete;
    EnvGuard& operator=(const EnvGuard&) = delete;
};

void writeScript(const std::filesystem::path& path, std::string_view body, mode_t mode = 0755) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file{path, std::ios::binary};
    file << "#!/bin/sh\n" << body;
    file.close();
    ::chmod(path.c_str(), mode);
}

std::string readText(const std::filesystem::path& path) {
    std::ifstream file{path, std::ios::binary};
    return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

}

TEST_CASE("hooks run in filename order and skip hidden and non-executable entries") {
    const TempDir directory;
    const auto log = directory.path / "order.log";
    const EnvGuard hooks{"LAPTOP_POWERCTL_HOOKS_DIR", directory.path.string()};
    const EnvGuard logVariable{"HOOK_LOG", log.string()};
    writeScript(directory.path / "20-second.sh", "echo second >> \"$HOOK_LOG\"\n");
    writeScript(directory.path / "10-first.sh", "echo first >> \"$HOOK_LOG\"\n");
    writeScript(directory.path / ".hidden.sh", "echo hidden >> \"$HOOK_LOG\"\n");
    writeScript(directory.path / "30-disabled.sh", "echo disabled >> \"$HOOK_LOG\"\n", 0644);
    std::filesystem::create_directories(directory.path / "40-directory");

    const auto entries = laptop_powerctl::listHooks(directory.path);
    REQUIRE(entries.size() == 5);
    REQUIRE(entries.at(0).name == ".hidden.sh");
    REQUIRE(entries.at(0).state == laptop_powerctl::HookState::Skipped);
    REQUIRE(entries.at(1).name == "10-first.sh");
    REQUIRE(entries.at(1).state == laptop_powerctl::HookState::Ok);
    REQUIRE(entries.at(2).name == "20-second.sh");
    REQUIRE(entries.at(3).name == "30-disabled.sh");
    REQUIRE(entries.at(3).state == laptop_powerctl::HookState::NotExecutable);
    REQUIRE(entries.at(4).name == "40-directory");
    REQUIRE(entries.at(4).state == laptop_powerctl::HookState::Skipped);

    const auto config = laptop_powerctl::loadConfig({}).value();
    const auto report = laptop_powerctl::runHooks(config, "ac", false, TEST_UID);
    REQUIRE(report.total == 2);
    REQUIRE(report.executed);
    REQUIRE_FALSE(report.failed);
    REQUIRE(readText(log) == "first\nsecond\n");
}

TEST_CASE("a symlink to an executable hook runs") {
    const TempDir directory;
    const auto log = directory.path / "symlink.log";
    const EnvGuard hooks{"LAPTOP_POWERCTL_HOOKS_DIR", (directory.path / "hooks.d").string()};
    const EnvGuard logVariable{"HOOK_LOG", log.string()};
    const auto target = directory.path / "display-niri.sh";
    writeScript(target, "echo linked >> \"$HOOK_LOG\"\n");
    std::filesystem::create_directories(directory.path / "hooks.d");
    std::filesystem::create_symlink(target, directory.path / "hooks.d" / "10-display");

    const auto entries = laptop_powerctl::listHooks(directory.path / "hooks.d");
    REQUIRE(entries.size() == 1);
    REQUIRE(entries.at(0).state == laptop_powerctl::HookState::Ok);

    const auto config = laptop_powerctl::loadConfig({}).value();
    const auto report = laptop_powerctl::runHooks(config, "ac", false, TEST_UID);
    REQUIRE(report.total == 1);
    REQUIRE(report.executed);
    REQUIRE_FALSE(report.failed);
    REQUIRE(readText(log) == "linked\n");
}

TEST_CASE("a broken symlink is skipped") {
    const TempDir directory;
    const EnvGuard hooks{"LAPTOP_POWERCTL_HOOKS_DIR", directory.path.string()};
    const auto link = directory.path / "10-broken";
    std::filesystem::create_symlink(directory.path / "missing.sh", link);

    const auto entries = laptop_powerctl::listHooks(directory.path);
    REQUIRE(entries.size() == 1);
    REQUIRE(entries.at(0).state == laptop_powerctl::HookState::Skipped);

    const auto config = laptop_powerctl::loadConfig({}).value();
    const auto report = laptop_powerctl::runHooks(config, "ac", false, TEST_UID);
    REQUIRE(report.total == 0);
    REQUIRE_FALSE(report.executed);
}

TEST_CASE("a symlink to a non-executable file is not executable") {
    const TempDir directory;
    const EnvGuard hooks{"LAPTOP_POWERCTL_HOOKS_DIR", directory.path.string()};
    const auto target = directory.path / "plain.sh";
    writeScript(target, "exit 0\n", 0644);
    std::filesystem::create_symlink(target, directory.path / "10-plain");

    const auto entries = laptop_powerctl::listHooks(directory.path);
    REQUIRE(entries.size() == 2);
    REQUIRE(entries.at(0).name == "10-plain");
    REQUIRE(entries.at(0).state == laptop_powerctl::HookState::NotExecutable);
    REQUIRE(entries.at(1).name == "plain.sh");
    REQUIRE(entries.at(1).state == laptop_powerctl::HookState::NotExecutable);
}

TEST_CASE("a missing hooks directory is a no-op") {
    const TempDir directory;
    const EnvGuard hooks{"LAPTOP_POWERCTL_HOOKS_DIR", (directory.path / "missing").string()};
    const auto config = laptop_powerctl::loadConfig({}).value();
    const auto report = laptop_powerctl::runHooks(config, "battery", false, TEST_UID);
    REQUIRE(report.total == 0);
    REQUIRE_FALSE(report.executed);
    REQUIRE_FALSE(report.failed);
}

TEST_CASE("hooks receive the event, profile and gpu in the environment") {
    const TempDir directory;
    const auto output = directory.path / "environment.log";
    const EnvGuard hooks{"LAPTOP_POWERCTL_HOOKS_DIR", directory.path.string()};
    const EnvGuard outputVariable{"HOOK_OUTPUT", output.string()};
    writeScript(directory.path / "10-environment.sh",
                "printf '%s|%s|%s\\n' \"$LAPTOP_POWERCTL_EVENT\" "
                "\"$LAPTOP_POWERCTL_PROFILE\" \"$LAPTOP_POWERCTL_GPU\" > \"$HOOK_OUTPUT\"\n");
    auto config = laptop_powerctl::loadConfig({}).value();
    config.acProfile = "performance";
    config.acGpu = "on";
    config.batteryProfile = "power-saver";
    config.batteryGpu = "off";

    REQUIRE(laptop_powerctl::runHooks(config, "ac", false, TEST_UID).failed == false);
    REQUIRE(readText(output) == "ac|performance|on\n");
    REQUIRE(laptop_powerctl::runHooks(config, "battery", false, TEST_UID).failed == false);
    REQUIRE(readText(output) == "battery|power-saver|off\n");
}

TEST_CASE("a failing hook marks the report and the remaining hooks still run") {
    const TempDir directory;
    const auto log = directory.path / "failure.log";
    const EnvGuard hooks{"LAPTOP_POWERCTL_HOOKS_DIR", directory.path.string()};
    const EnvGuard logVariable{"HOOK_LOG", log.string()};
    writeScript(directory.path / "10-fail.sh", "exit 1\n");
    writeScript(directory.path / "20-after.sh", "echo after >> \"$HOOK_LOG\"\n");
    const auto config = laptop_powerctl::loadConfig({}).value();

    const auto report = laptop_powerctl::runHooks(config, "ac", false, TEST_UID);
    REQUIRE(report.total == 2);
    REQUIRE(report.failed);
    REQUIRE(readText(log) == "after\n");
}

TEST_CASE("a timed out hook has its whole process group killed") {
    const TempDir directory;
    const auto marker = directory.path / "marker";
    const EnvGuard markerVariable{"HOOK_MARKER", marker.string()};
    writeScript(directory.path / "slow.sh", "(sleep 1; touch \"$HOOK_MARKER\") & wait\n");
    const auto result = laptop_powerctl::runHookFile(
        directory.path / "slow.sh", std::chrono::milliseconds{100}, {});
    REQUIRE(result.timedOut);
    REQUIRE(result.status == -1);
    std::this_thread::sleep_for(std::chrono::milliseconds{1200});
    REQUIRE_FALSE(std::filesystem::exists(marker));
}

TEST_CASE("hooks do not run as root") {
    REQUIRE_FALSE(laptop_powerctl::hookRunsAsUser(0));
    REQUIRE(laptop_powerctl::hookRunsAsUser(1000));
    REQUIRE(laptop_powerctl::hookRunsAsUser(65534));

    const TempDir directory;
    const auto log = directory.path / "root.log";
    const EnvGuard hooks{"LAPTOP_POWERCTL_HOOKS_DIR", directory.path.string()};
    const EnvGuard logVariable{"HOOK_LOG", log.string()};
    writeScript(directory.path / "10-first.sh", "echo first >> \"$HOOK_LOG\"\n");
    const auto config = laptop_powerctl::loadConfig({}).value();

    const auto report = laptop_powerctl::runHooks(config, "ac", false, 0);
    REQUIRE(report.total == 1);
    REQUIRE_FALSE(report.executed);
    REQUIRE_FALSE(report.failed);
    REQUIRE_FALSE(std::filesystem::exists(log));
}

TEST_CASE("a hook with a missing interpreter reports a spawn failure") {
    if (std::getenv("LAPTOP_POWERCTL_UNDER_VALGRIND") != nullptr)
        SKIP("valgrind aborts execve with a missing interpreter");
    const TempDir directory;
    const auto path = directory.path / "bad-shebang.sh";
    {
        std::ofstream file{path, std::ios::binary};
        file << "#!/nonexistent/laptop-powerctl-interpreter\nexit 0\n";
    }
    ::chmod(path.c_str(), 0755);
    const auto result = laptop_powerctl::runHookFile(path, std::chrono::seconds{2}, {});
    REQUIRE_FALSE(result.timedOut);
    REQUIRE(result.spawnFailed);
    REQUIRE(result.status == -1);
    REQUIRE(result.output.empty());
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

TEST_CASE("hook output is bounded while the pipe keeps draining") {
    const TempDir directory;
    writeScript(directory.path / "noisy.sh",
                "i=0\n"
                "while [ \"$i\" -lt 3000 ]; do\n"
                "    printf '%0100d\\n' 0\n"
                "    i=$((i + 1))\n"
                "done\n");
    const auto result =
        laptop_powerctl::runHookFile(directory.path / "noisy.sh", std::chrono::seconds{5}, {});
    REQUIRE_FALSE(result.timedOut);
    REQUIRE(result.status == 0);
    REQUIRE(result.output.size() ==
            laptop_powerctl::HOOK_OUTPUT_LIMIT + laptop_powerctl::HOOK_TRUNCATED_MARKER.size() + 1);
    REQUIRE(result.output.ends_with(std::string{laptop_powerctl::HOOK_TRUNCATED_MARKER} + "\n"));
}
