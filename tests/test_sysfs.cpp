#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <unistd.h>

#include "npowerctl/sysfs.hpp"

namespace {

const std::filesystem::path FIXTURES{"tests/fixtures"};

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        path = std::filesystem::temp_directory_path() /
               ("npowerctl-test-" + std::to_string(::getpid()) + "-" +
                std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        std::filesystem::create_directories(path);
    }

    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

} // namespace

TEST_CASE("read trims newline") {
    const auto value = npowerctl::readSysfs(FIXTURES / "sys", "class/power_supply/ADP0/online");
    REQUIRE(value.has_value());
    REQUIRE(*value == "1");
}

TEST_CASE("missing file is NotFound") {
    const auto value = npowerctl::readSysfs(FIXTURES / "sys", "class/power_supply/BAT0/missing");
    REQUIRE_FALSE(value.has_value());
    REQUIRE(value.error() == npowerctl::Error::NotFound);
}

TEST_CASE("long values are returned whole") {
    const auto value =
        npowerctl::readSysfs(FIXTURES / "sys", "class/power_supply/BAT0/charge_types");
    REQUIRE(value.has_value());
    REQUIRE(*value == "Fast [Standard] Long_Life");
}

TEST_CASE("write round trip") {
    TempDir directory;
    REQUIRE(npowerctl::writeSysfs(directory.path, "mode", "aggressive").has_value());
    const auto value = npowerctl::readSysfs(directory.path, "mode");
    REQUIRE(value.has_value());
    REQUIRE(*value == "aggressive");
}

TEST_CASE("exists checks files and directories") {
    REQUIRE(npowerctl::sysfsExists(FIXTURES / "sys", "class/power_supply/BAT0/capacity"));
    REQUIRE(npowerctl::sysfsExists(FIXTURES / "sys", "class/power_supply/BAT0"));
    REQUIRE_FALSE(npowerctl::sysfsExists(FIXTURES / "sys", "class/power_supply/BAT0/missing"));
}
