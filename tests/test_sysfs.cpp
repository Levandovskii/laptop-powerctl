#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <unistd.h>

#include "laptop-powerctl/sysfs.hpp"

namespace {

const std::filesystem::path FIXTURES{"tests/fixtures"};

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        path = std::filesystem::temp_directory_path() /
               ("laptop-powerctl-test-" + std::to_string(::getpid()) + "-" +
                std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        std::filesystem::create_directories(path);
    }

    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

}

TEST_CASE("read trims newline") {
    const auto value = laptop_powerctl::readSysfs(FIXTURES / "sys", "class/power_supply/AC/online");
    REQUIRE(value.has_value());
    REQUIRE(*value == "1");
}

TEST_CASE("missing file is NotFound") {
    const auto value =
        laptop_powerctl::readSysfs(FIXTURES / "sys", "class/power_supply/BAT/missing");
    REQUIRE_FALSE(value.has_value());
    REQUIRE(value.error() == laptop_powerctl::Error::NotFound);
}

TEST_CASE("long values are returned whole") {
    const auto value =
        laptop_powerctl::readSysfs(FIXTURES / "sys", "class/power_supply/BAT/charge_types");
    REQUIRE(value.has_value());
    REQUIRE(*value == "Fast [Standard] Long_Life");
}

TEST_CASE("permission errors are io") {
    if (::geteuid() == 0)
        SKIP("requires an unprivileged user");
    TempDir directory;
    const auto path = directory.path / "secret";
    std::ofstream{path} << "hidden";
    std::filesystem::permissions(path, std::filesystem::perms::none);
    const auto value = laptop_powerctl::readSysfs(directory.path, "secret");
    REQUIRE_FALSE(value.has_value());
    REQUIRE(value.error() == laptop_powerctl::Error::Io);
}

TEST_CASE("write round trip") {
    TempDir directory;
    REQUIRE(laptop_powerctl::writeSysfs(directory.path, "mode", "aggressive").has_value());
    const auto value = laptop_powerctl::readSysfs(directory.path, "mode");
    REQUIRE(value.has_value());
    REQUIRE(*value == "aggressive");
}

TEST_CASE("exists checks files and directories") {
    REQUIRE(laptop_powerctl::sysfsExists(FIXTURES / "sys", "class/power_supply/BAT/capacity"));
    REQUIRE(laptop_powerctl::sysfsExists(FIXTURES / "sys", "class/power_supply/BAT"));
    REQUIRE_FALSE(laptop_powerctl::sysfsExists(FIXTURES / "sys", "class/power_supply/BAT/missing"));
}
