#include <catch2/catch_test_macros.hpp>

#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#include "niri-powerctl/exec.hpp"
#include "niri-powerctl/pm.hpp"

namespace {

niri_powerctl::GpuPaths fixturePaths(std::string_view sysfs, std::string_view proc) {
    niri_powerctl::GpuPaths paths;
    paths.sysfsRoot = std::filesystem::path{"tests/fixtures"} / sysfs;
    paths.procRoot = std::filesystem::path{"tests/fixtures"} / proc;
    paths.pinPath = std::filesystem::temp_directory_path() /
                    ("niri-powerctl-helper-none-" + std::to_string(getpid()) + ".pin");
    paths.helperPath = "/bin/true";
    return paths;
}

}

TEST_CASE("helper refuses to unload a busy gpu") {
    const auto result = niri_powerctl::helperGpuOff(fixturePaths("sys_mod_loaded", "proc_busy"));
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == niri_powerctl::Error::Busy);
}

TEST_CASE("helper does nothing when the stack is already unloaded") {
    REQUIRE(niri_powerctl::helperGpuOff(fixturePaths("sys_mod_empty", "proc_busy")).has_value());
    REQUIRE(niri_powerctl::helperGpuOn(fixturePaths("sys_mod_loaded", "proc_empty")).has_value());
}

TEST_CASE("helper sanitizes the environment before dispatch") {
    setenv("PYTHONPATH", "/tmp/niri-powerctl-should-not-survive", 1);
    const pid_t pid = fork();
    REQUIRE(pid >= 0);
    if (pid == 0) {
        niri_powerctl::sanitizeEnvironment();
        const char* pythonPath = std::getenv("PYTHONPATH");
        const char* path = std::getenv("PATH");
        _exit(pythonPath == nullptr && path != nullptr ? 0 : 1);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) == -1) {
        if (errno != EINTR) {
            unsetenv("PYTHONPATH");
            FAIL("waitpid failed");
        }
    }
    REQUIRE(WIFEXITED(status));
    REQUIRE(WEXITSTATUS(status) == 0);
    REQUIRE(std::getenv("PYTHONPATH") != nullptr);
    unsetenv("PYTHONPATH");
}

TEST_CASE("helper rejects a wrong argument count") {
    const std::vector<std::string> command{NIRI_POWERCTL_HELPER_BINARY};
    const auto status = niri_powerctl::runCommandStatus(command);
    REQUIRE(status.has_value());
    if (*status == 1)
        SKIP("the test user is not in the wheel or sudo group");
    REQUIRE(*status == 2);
}

TEST_CASE("helper rejects extra arguments") {
    const std::vector<std::string> command{NIRI_POWERCTL_HELPER_BINARY, "gpu-on", "extra"};
    const auto status = niri_powerctl::runCommandStatus(command);
    REQUIRE(status.has_value());
    if (*status == 1)
        SKIP("the test user is not in the wheel or sudo group");
    REQUIRE(*status == 2);
}
