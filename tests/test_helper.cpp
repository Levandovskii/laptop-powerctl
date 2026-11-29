#include <catch2/catch_test_macros.hpp>

#include <filesystem>

#include "niri-powerctl/pm.hpp"

namespace {

niri_powerctl::GpuPaths fixturePaths(std::string_view sysfs, std::string_view proc) {
    niri_powerctl::GpuPaths paths;
    paths.sysfsRoot = std::filesystem::path{"tests/fixtures"} / sysfs;
    paths.procRoot = std::filesystem::path{"tests/fixtures"} / proc;
    paths.pinPath = "/tmp/niri-powerctl-helper-none.pin";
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
