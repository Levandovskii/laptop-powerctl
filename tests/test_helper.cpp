#include <catch2/catch_test_macros.hpp>

#include <filesystem>

#include "powerctl/pm.hpp"

namespace {

powerctl::GpuPaths fixturePaths(std::string_view sysfs, std::string_view proc) {
    powerctl::GpuPaths paths;
    paths.sysfsRoot = std::filesystem::path{"tests/fixtures"} / sysfs;
    paths.procRoot = std::filesystem::path{"tests/fixtures"} / proc;
    paths.pinPath = "/tmp/powerctl-helper-none.pin";
    paths.helperPath = "/bin/true";
    return paths;
}

}

TEST_CASE("helper refuses to unload a busy gpu") {
    const auto result = powerctl::helperGpuOff(fixturePaths("sys_mod_loaded", "proc_busy"));
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == powerctl::Error::Busy);
}

TEST_CASE("helper does nothing when the stack is already unloaded") {
    REQUIRE(powerctl::helperGpuOff(fixturePaths("sys_mod_empty", "proc_busy")).has_value());
    REQUIRE(powerctl::helperGpuOn(fixturePaths("sys_mod_loaded", "proc_empty")).has_value());
}
