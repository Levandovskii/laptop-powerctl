#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

#include "laptop-powerctl/charge.hpp"

namespace {

std::filesystem::path makeTempDir(std::string_view prefix) {
    const auto pattern =
        (std::filesystem::temp_directory_path() / (std::string{prefix} + "-XXXXXX")).string();
    std::vector<char> buffer{pattern.begin(), pattern.end()};
    buffer.push_back('\0');
    const char* created = ::mkdtemp(buffer.data());
    if (created == nullptr)
        throw std::runtime_error{"mkdtemp failed"};
    return std::filesystem::path{created};
}

void writeText(const std::filesystem::path& path, std::string_view text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file{path, std::ios::binary | std::ios::trunc};
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
}

std::string readText(const std::filesystem::path& path) {
    std::ifstream file{path, std::ios::binary};
    return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

struct ChargeTree {
    std::filesystem::path root;

    ChargeTree() : root{makeTempDir("laptop-powerctl-charge")} {
    }

    ~ChargeTree() {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }

    std::filesystem::path supply(std::string_view name) const {
        return root / "class/power_supply" / name;
    }

    std::filesystem::path platform(std::string_view name) const {
        return root / "bus/platform/devices" / name;
    }

    void battery(std::string_view name, bool end, bool start) const {
        writeText(supply(name) / "type", "Battery\n");
        if (end)
            writeText(supply(name) / "charge_control_end_threshold", "80\n");
        if (start)
            writeText(supply(name) / "charge_control_start_threshold", "75\n");
    }

    void conservation(std::string_view name, std::string_view value) const {
        writeText(platform(name) / "conservation_mode", std::string{value} + "\n");
    }

    ChargeTree(const ChargeTree&) = delete;
    ChargeTree& operator=(const ChargeTree&) = delete;
};

}

TEST_CASE("the charge device reports the limit and the start threshold") {
    const ChargeTree tree;
    tree.battery("BAT0", true, true);
    const auto device = laptop_powerctl::chargeDevice(tree.root);
    REQUIRE(device.has_value());
    REQUIRE(device->name == "BAT0");
    REQUIRE(device->limit == 80);
    REQUIRE(device->start.has_value());
    REQUIRE(*device->start == 75);
}

TEST_CASE("a battery without a start threshold has no start") {
    const ChargeTree tree;
    tree.battery("BAT0", true, false);
    const auto device = laptop_powerctl::chargeDevice(tree.root);
    REQUIRE(device.has_value());
    REQUIRE(device->limit == 80);
    REQUIRE_FALSE(device->start.has_value());
}

TEST_CASE("a battery without the end threshold has no limit") {
    const ChargeTree tree;
    tree.battery("BAT0", false, true);
    const auto device = laptop_powerctl::chargeDevice(tree.root);
    REQUIRE(device.has_value());
    REQUIRE(device->name == "BAT0");
    REQUIRE_FALSE(device->limit.has_value());
    REQUIRE(*device->start == 75);
}

TEST_CASE("a non-battery supply is ignored") {
    const ChargeTree tree;
    writeText(tree.supply("AC") / "type", "Mains\n");
    writeText(tree.supply("AC") / "charge_control_end_threshold", "80\n");
    REQUIRE_FALSE(laptop_powerctl::chargeDevice(tree.root).has_value());

    tree.battery("BAT0", true, false);
    const auto device = laptop_powerctl::chargeDevice(tree.root);
    REQUIRE(device.has_value());
    REQUIRE(device->name == "BAT0");
}

TEST_CASE("a malformed limit leaves the device usable") {
    const ChargeTree tree;
    writeText(tree.supply("BAT0") / "type", "Battery\n");
    writeText(tree.supply("BAT0") / "charge_control_end_threshold", "half\n");
    const auto device = laptop_powerctl::chargeDevice(tree.root);
    REQUIRE(device.has_value());
    REQUIRE_FALSE(device->limit.has_value());
}

TEST_CASE("a tree without a battery is unsupported") {
    const ChargeTree tree;
    REQUIRE_FALSE(laptop_powerctl::chargeDevice(tree.root).has_value());
    REQUIRE(laptop_powerctl::chargeDevice(tree.root).error() ==
            laptop_powerctl::Error::Unsupported);
}

TEST_CASE("the charge limit write reaches the end threshold") {
    const ChargeTree tree;
    tree.battery("BAT0", true, true);
    REQUIRE(laptop_powerctl::chargeLimitWrite(tree.root, "BAT0", 65).has_value());
    const auto end = tree.supply("BAT0") / "charge_control_end_threshold";
    const auto start = tree.supply("BAT0") / "charge_control_start_threshold";
    REQUIRE(readText(end) == "65");
    REQUIRE(readText(start) == "75\n");
}

TEST_CASE("the charge limit write validates the name and the percent") {
    const ChargeTree tree;
    tree.battery("BAT0", true, false);
    REQUIRE_FALSE(laptop_powerctl::chargeLimitWrite(tree.root, "../BAT0", 65).has_value());
    REQUIRE(laptop_powerctl::chargeLimitWrite(tree.root, "../BAT0", 65).error() ==
            laptop_powerctl::Error::Invalid);
    REQUIRE(laptop_powerctl::chargeLimitWrite(tree.root, "BAT0", 0).error() ==
            laptop_powerctl::Error::Invalid);
    REQUIRE(laptop_powerctl::chargeLimitWrite(tree.root, "BAT0", 101).error() ==
            laptop_powerctl::Error::Invalid);
}

TEST_CASE("charge names accept the sysfs alphabet") {
    REQUIRE(laptop_powerctl::chargeNameValid("BAT0"));
    REQUIRE(laptop_powerctl::chargeNameValid("macsmc_battery-0"));
    REQUIRE_FALSE(laptop_powerctl::chargeNameValid(""));
    REQUIRE_FALSE(laptop_powerctl::chargeNameValid("BAT/0"));
    REQUIRE_FALSE(laptop_powerctl::chargeNameValid(std::string(65, 'B')));
    REQUIRE_FALSE(laptop_powerctl::chargeNameValid("."));
    REQUIRE_FALSE(laptop_powerctl::chargeNameValid(".."));
    REQUIRE_FALSE(laptop_powerctl::chargeNameValid(".BAT0"));
}

TEST_CASE("the helper parses the charge percentage") {
    const ChargeTree tree;
    tree.battery("BAT0", true, false);
    REQUIRE(laptop_powerctl::helperChargeSet(tree.root, "BAT0", "65").has_value());
    REQUIRE(readText(tree.supply("BAT0") / "charge_control_end_threshold") == "65");
    REQUIRE(laptop_powerctl::helperChargeSet(tree.root, "BAT0", "abc").error() ==
            laptop_powerctl::Error::Invalid);
    REQUIRE(laptop_powerctl::helperChargeSet(tree.root, "BAT0", "0").error() ==
            laptop_powerctl::Error::Invalid);
    REQUIRE(laptop_powerctl::helperChargeSet(tree.root, "..", "65").error() ==
            laptop_powerctl::Error::Invalid);
}

TEST_CASE("the conservation device reports the platform attribute") {
    const ChargeTree tree;
    tree.conservation("VPC2004:00", "0");
    const auto disabled = laptop_powerctl::conservationDevice(tree.root);
    REQUIRE(disabled.has_value());
    REQUIRE(disabled->name == "VPC2004:00");
    REQUIRE_FALSE(disabled->enabled);

    tree.conservation("VPC2004:00", "1");
    const auto enabled = laptop_powerctl::conservationDevice(tree.root);
    REQUIRE(enabled.has_value());
    REQUIRE(enabled->enabled);

    REQUIRE(laptop_powerctl::conservationNameValid("VPC2004:00"));
    REQUIRE(laptop_powerctl::conservationNameValid("ideapad.acpi-0"));
    REQUIRE_FALSE(laptop_powerctl::conservationNameValid(""));
    REQUIRE_FALSE(laptop_powerctl::conservationNameValid("VPC/2004"));
    REQUIRE_FALSE(laptop_powerctl::conservationNameValid(std::string(65, 'V')));
    REQUIRE_FALSE(laptop_powerctl::conservationNameValid("."));
    REQUIRE_FALSE(laptop_powerctl::conservationNameValid(".."));
    REQUIRE_FALSE(laptop_powerctl::conservationNameValid(".ideapad"));
}

TEST_CASE("a machine without a conservation device is unsupported") {
    const ChargeTree tree;
    REQUIRE_FALSE(laptop_powerctl::conservationDevice(tree.root).has_value());
    REQUIRE(laptop_powerctl::conservationDevice(tree.root).error() ==
            laptop_powerctl::Error::Unsupported);
}

TEST_CASE("a malformed conservation value is ignored") {
    const ChargeTree tree;
    tree.conservation("VPC2004:00", "2");
    REQUIRE_FALSE(laptop_powerctl::conservationDevice(tree.root).has_value());
}

TEST_CASE("the conservation write reaches the platform attribute") {
    const ChargeTree tree;
    tree.conservation("VPC2004:00", "0");
    REQUIRE(laptop_powerctl::conservationWrite(tree.root, "VPC2004:00", true).has_value());
    const auto path = tree.platform("VPC2004:00") / "conservation_mode";
    REQUIRE(readText(path) == "1");
    REQUIRE(laptop_powerctl::conservationWrite(tree.root, "VPC2004:00", false).has_value());
    REQUIRE(readText(path) == "0");
    REQUIRE(laptop_powerctl::conservationWrite(tree.root, "VPC/2004", true).error() ==
            laptop_powerctl::Error::Invalid);
}

TEST_CASE("the helper maps on and off to the conservation flag") {
    const ChargeTree tree;
    tree.conservation("VPC2004:00", "0");
    const auto path = tree.platform("VPC2004:00") / "conservation_mode";
    REQUIRE(laptop_powerctl::helperConservationSet(tree.root, "VPC2004:00", "on").has_value());
    REQUIRE(readText(path) == "1");
    REQUIRE(laptop_powerctl::helperConservationSet(tree.root, "VPC2004:00", "off").has_value());
    REQUIRE(readText(path) == "0");
    REQUIRE(laptop_powerctl::helperConservationSet(tree.root, "VPC2004:00", "1").error() ==
            laptop_powerctl::Error::Invalid);
    REQUIRE(laptop_powerctl::helperConservationSet(tree.root, "VPC2004:00", "").error() ==
            laptop_powerctl::Error::Invalid);
    REQUIRE(laptop_powerctl::helperConservationSet(tree.root, "..", "on").error() ==
            laptop_powerctl::Error::Invalid);
    REQUIRE(laptop_powerctl::helperConservationSet(tree.root, ".", "on").error() ==
            laptop_powerctl::Error::Invalid);
}
