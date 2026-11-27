#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "powerctl/gpu.hpp"

namespace {

const std::filesystem::path FIXTURES{"tests/fixtures"};

powerctl::GpuPaths fixturePaths(std::string_view sysfs, std::string_view proc,
                      std::filesystem::path pin = "/tmp/powerctl-none.pin") {
    powerctl::GpuPaths paths;
    paths.sysfsRoot = FIXTURES / sysfs;
    paths.procRoot = FIXTURES / proc;
    paths.pinPath = std::move(pin);
    paths.helperPath = "/bin/true";
    return paths;
}

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        path = std::filesystem::temp_directory_path() / "powerctl-gpu-test";
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }

    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

}

TEST_CASE("gpu state from module directory") {
    REQUIRE(powerctl::gpuStateOf(fixturePaths("sys_mod_loaded", "proc_empty")) ==
            powerctl::GpuState::Loaded);
    REQUIRE(powerctl::gpuStateOf(fixturePaths("sys_mod_core", "proc_empty")) ==
            powerctl::GpuState::Loaded);
    REQUIRE(powerctl::gpuStateOf(fixturePaths("sys_mod_empty", "proc_empty")) ==
            powerctl::GpuState::Unloaded);
    REQUIRE(powerctl::gpuStateOf(fixturePaths("not_a_sysfs", "proc_empty")) ==
            powerctl::GpuState::Unknown);
}

TEST_CASE("busy pids are found through file descriptors") {
    const auto busy = powerctl::gpuBusyPids(fixturePaths("sys_mod_loaded", "proc_busy"));
    REQUIRE(busy == std::vector<pid_t>{1234});
    REQUIRE(powerctl::gpuBusyPids(fixturePaths("sys_mod_loaded", "proc_empty")).empty());
}

TEST_CASE("module order respects dependencies") {
    REQUIRE(powerctl::unloadOrder() == std::vector<std::string>{"nvidia_drm", "nvidia_uvm",
                                                                "nvidia_modeset", "nvidia"});
    REQUIRE(powerctl::loadOrder() == std::vector<std::string>{"nvidia_drm", "nvidia_uvm"});
}

TEST_CASE("manual pin is a marker, not a pid") {
    TempDir directory;
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    REQUIRE(powerctl::gpuPinWrite(paths, true).has_value());
    std::ifstream file{paths.pinPath};
    std::string content;
    file >> content;
    REQUIRE(content == "manual");
    REQUIRE(powerctl::gpuPinned(paths));
    REQUIRE(powerctl::gpuPinWrite(paths, false).has_value());
}

TEST_CASE("pin lifecycle") {
    TempDir directory;
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    REQUIRE_FALSE(powerctl::gpuPinned(paths));
    REQUIRE(powerctl::gpuPinWrite(paths, true).has_value());
    REQUIRE(powerctl::gpuPinned(paths));
    REQUIRE(powerctl::gpuPinWrite(paths, false).has_value());
    REQUIRE_FALSE(powerctl::gpuPinned(paths));
}

TEST_CASE("stale pin is ignored") {
    TempDir directory;
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    {
        std::ofstream file{paths.pinPath};
        file << "999999\n";
    }
    REQUIRE_FALSE(powerctl::gpuPinned(paths));
    REQUIRE_FALSE(std::filesystem::exists(paths.pinPath));
}

TEST_CASE("unload is refused when pinned") {
    TempDir directory;
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    REQUIRE(powerctl::gpuPinWrite(paths, true).has_value());
    const auto result = powerctl::gpuUnload(paths, true);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == powerctl::Error::Busy);
}

TEST_CASE("unload is refused when busy") {
    auto paths = fixturePaths("sys_mod_loaded", "proc_busy");
    const auto result = powerctl::gpuUnload(paths, true);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == powerctl::Error::Busy);
}

TEST_CASE("unload dry run prints the plan") {
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty");
    REQUIRE(powerctl::gpuUnload(paths, true).has_value());
}

TEST_CASE("already unloaded is a no-op") {
    auto paths = fixturePaths("sys_mod_empty", "proc_busy");
    REQUIRE(powerctl::gpuUnload(paths, true).has_value());
}

TEST_CASE("gpu run restores the eco state") {
    TempDir directory;
    const auto systemDir = directory.path / "sys";
    const auto moduleDir = systemDir / "module";
    std::filesystem::create_directories(moduleDir);
    const auto helper = directory.path / "helper";
    {
        std::ofstream file{helper};
        file << "#!/bin/sh\n"
                "case \"$1\" in\n"
                "  gpu-on) mkdir -p \"$SYSDIR/module/nvidia_drm\" ;;\n"
                "  gpu-off) rm -rf \"$SYSDIR/module/nvidia_drm\" ;;\n"
                "esac\n";
    }
    std::filesystem::permissions(helper, std::filesystem::perms::owner_exec |
                                             std::filesystem::perms::owner_read |
                                             std::filesystem::perms::owner_write);
    setenv("SYSDIR", systemDir.c_str(), 1);
    powerctl::GpuPaths paths;
    paths.sysfsRoot = systemDir;
    paths.procRoot = FIXTURES / "proc_empty";
    paths.pinPath = directory.path / "gpu.pin";
    paths.helperPath = helper;
    const std::vector<std::string> command{"true"};
    const auto result = powerctl::gpuRun(paths, command);
    unsetenv("SYSDIR");
    REQUIRE(result.has_value());
    REQUIRE(*result == 0);
    REQUIRE(powerctl::gpuStateOf(paths) == powerctl::GpuState::Unloaded);
    REQUIRE_FALSE(powerctl::gpuPinned(paths));
}
