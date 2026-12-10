#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

#include "laptop-powerctl/brightness.hpp"

namespace {

std::filesystem::path makeTempDir() {
    const auto pattern =
        (std::filesystem::temp_directory_path() / "laptop-powerctl-brightness-XXXXXX").string();
    std::vector<char> buffer{pattern.begin(), pattern.end()};
    buffer.push_back('\0');
    const char* created = ::mkdtemp(buffer.data());
    if (created == nullptr)
        return {};
    return std::filesystem::path{created};
}

struct TempDir {
    std::filesystem::path path;

    TempDir() : path{makeTempDir()} {
    }

    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

void writeText(const std::filesystem::path& path, std::string_view text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file{path, std::ios::binary | std::ios::trunc};
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
}

std::string readText(const std::filesystem::path& path) {
    std::ifstream file{path, std::ios::binary};
    return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

void makeDevice(const std::filesystem::path& root,
                std::string_view name,
                int current,
                int maximum) {
    const auto directory = root / "class/backlight" / name;
    std::filesystem::create_directories(directory);
    writeText(directory / "brightness", std::to_string(current));
    writeText(directory / "max_brightness", std::to_string(maximum));
}

void makePciDevice(const std::filesystem::path& root, std::string_view identifier, int bootVga) {
    const auto device = root / "bus/pci/devices" / identifier;
    std::filesystem::create_directories(device);
    writeText(device / "boot_vga", std::to_string(bootVga));
}

void linkDevice(const std::filesystem::path& root,
                std::string_view name,
                std::string_view identifier) {
    std::filesystem::create_directory_symlink(root / "bus/pci/devices" / identifier,
                                              root / "class/backlight" / name / "device");
}

}

TEST_CASE("backlight find prefers the boot vga device") {
    const TempDir directory;
    makeDevice(directory.path, "a_nvidia", 10, 100);
    makeDevice(directory.path, "intel_backlight", 350, 496);
    makePciDevice(directory.path, "0000:01:00.0", 0);
    makePciDevice(directory.path, "0000:00:02.0", 1);
    linkDevice(directory.path, "a_nvidia", "0000:01:00.0");
    linkDevice(directory.path, "intel_backlight", "0000:00:02.0");

    const auto device = laptop_powerctl::backlightFind(directory.path, "");
    REQUIRE(device.has_value());
    REQUIRE(device->name == "intel_backlight");
    REQUIRE(device->current == 350);
    REQUIRE(device->maximum == 496);
    REQUIRE(device->path == directory.path / "class/backlight/intel_backlight");
}

TEST_CASE("backlight find honours an override") {
    const TempDir directory;
    makeDevice(directory.path, "intel_backlight", 350, 496);
    makeDevice(directory.path, "a_nvidia", 10, 100);
    makePciDevice(directory.path, "0000:00:02.0", 1);
    linkDevice(directory.path, "intel_backlight", "0000:00:02.0");

    const auto device = laptop_powerctl::backlightFind(directory.path, "a_nvidia");
    REQUIRE(device.has_value());
    REQUIRE(device->name == "a_nvidia");
    REQUIRE(device->current == 10);
    REQUIRE(device->maximum == 100);
}

TEST_CASE("a missing override is not found") {
    const TempDir directory;
    makeDevice(directory.path, "intel_backlight", 350, 496);

    const auto device = laptop_powerctl::backlightFind(directory.path, "nvidia_0");
    REQUIRE_FALSE(device.has_value());
    REQUIRE(device.error() == laptop_powerctl::Error::NotFound);
}

TEST_CASE("no backlight directory is unsupported") {
    const TempDir directory;
    std::filesystem::create_directories(directory.path / "class");

    const auto device = laptop_powerctl::backlightFind(directory.path, "");
    REQUIRE_FALSE(device.has_value());
    REQUIRE(device.error() == laptop_powerctl::Error::Unsupported);
}

TEST_CASE("without a boot vga match the first usable name wins") {
    const TempDir directory;
    makeDevice(directory.path, "aaa_zero", 0, 0);
    makeDevice(directory.path, "acpi_video1", 50, 100);
    makeDevice(directory.path, "b_panel", 5, 10);

    const auto device = laptop_powerctl::backlightFind(directory.path, "");
    REQUIRE(device.has_value());
    REQUIRE(device->name == "acpi_video1");
}

TEST_CASE("backlight write clamps the percent") {
    const TempDir directory;
    makeDevice(directory.path, "intel_backlight", 50, 496);
    const auto brightness = directory.path / "class/backlight/intel_backlight/brightness";

    REQUIRE(laptop_powerctl::backlightWrite(directory.path, "intel_backlight", 0).has_value());
    REQUIRE(readText(brightness) == "4");

    REQUIRE(laptop_powerctl::backlightWrite(directory.path, "intel_backlight", 40).has_value());
    REQUIRE(readText(brightness) == "198");

    REQUIRE(laptop_powerctl::backlightWrite(directory.path, "intel_backlight", 200).has_value());
    REQUIRE(readText(brightness) == "496");
}

TEST_CASE("backlight write validates the name") {
    const TempDir directory;
    makeDevice(directory.path, "intel_backlight", 50, 496);

    for (const auto* name : {"../x", "a/b", ""}) {
        const auto result = laptop_powerctl::backlightWrite(directory.path, name, 40);
        REQUIRE_FALSE(result.has_value());
        REQUIRE(result.error() == laptop_powerctl::Error::Invalid);
    }
}

TEST_CASE("backlight write needs a device") {
    const TempDir directory;
    const auto result = laptop_powerctl::backlightWrite(directory.path, "intel_backlight", 40);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::NotFound);
}

TEST_CASE("helper brightness set writes the device") {
    const TempDir directory;
    makeDevice(directory.path, "intel_backlight", 50, 200);

    REQUIRE(
        laptop_powerctl::helperBrightnessSet(directory.path, "intel_backlight", "25").has_value());
    REQUIRE(readText(directory.path / "class/backlight/intel_backlight/brightness") == "50");
}

TEST_CASE("helper brightness set rejects an invalid name") {
    const TempDir directory;
    makeDevice(directory.path, "intel_backlight", 50, 200);

    const auto result = laptop_powerctl::helperBrightnessSet(directory.path, "../x", "25");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Invalid);
}

TEST_CASE("helper brightness set rejects an invalid percent") {
    const TempDir directory;
    makeDevice(directory.path, "intel_backlight", 50, 200);

    const auto result =
        laptop_powerctl::helperBrightnessSet(directory.path, "intel_backlight", "x");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Invalid);
}
