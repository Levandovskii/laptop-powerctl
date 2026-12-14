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

    void battery(std::string_view name, bool end, bool start) const {
        writeText(supply(name) / "type", "Battery\n");
        if (end)
            writeText(supply(name) / "charge_control_end_threshold", "80\n");
        if (start)
            writeText(supply(name) / "charge_control_start_threshold", "75\n");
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

TEST_CASE("a battery without the end threshold is unsupported") {
    const ChargeTree tree;
    tree.battery("BAT0", false, true);
    const auto device = laptop_powerctl::chargeDevice(tree.root);
    REQUIRE_FALSE(device.has_value());
    REQUIRE(device.error() == laptop_powerctl::Error::Unsupported);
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

TEST_CASE("a malformed limit is unsupported") {
    const ChargeTree tree;
    writeText(tree.supply("BAT0") / "type", "Battery\n");
    writeText(tree.supply("BAT0") / "charge_control_end_threshold", "half\n");
    const auto device = laptop_powerctl::chargeDevice(tree.root);
    REQUIRE_FALSE(device.has_value());
    REQUIRE(device.error() == laptop_powerctl::Error::Unsupported);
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
}
