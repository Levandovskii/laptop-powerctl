#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <unistd.h>

#include "laptop-powerctl/status.hpp"

namespace {

std::string captureStatus(const std::filesystem::path& sysfsRoot,
                          const laptop_powerctl::Config& config,
                          bool json) {
    const auto path = std::filesystem::temp_directory_path() /
                      ("laptop-powerctl-status-" + std::to_string(::getpid()) + ".json");
    std::fflush(stdout);
    const int saved = ::dup(STDOUT_FILENO);
    const int descriptor = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (descriptor >= 0) {
        ::dup2(descriptor, STDOUT_FILENO);
        ::close(descriptor);
    }
    unsetenv("NIRI_SOCKET");
    const auto result = laptop_powerctl::printStatus(sysfsRoot, config, json);
    std::fflush(stdout);
    if (saved >= 0) {
        ::dup2(saved, STDOUT_FILENO);
        ::close(saved);
    }
    REQUIRE(descriptor >= 0);
    REQUIRE(result.has_value());
    std::ifstream file{path};
    const std::string text{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    std::error_code error;
    std::filesystem::remove(path, error);
    return text;
}

std::string captureStatusJson(const std::filesystem::path& sysfsRoot) {
    return captureStatus(sysfsRoot, laptop_powerctl::Config{}, true);
}

}

TEST_CASE("active charge type is read from the bracket") {
    REQUIRE(laptop_powerctl::activeChargeType("Fast [Standard] Long_Life") == "Standard");
    REQUIRE(laptop_powerctl::activeChargeType("[Long_Life] Fast") == "Long_Life");
    REQUIRE(laptop_powerctl::activeChargeType("Standard") == "Standard");
    REQUIRE_FALSE(laptop_powerctl::activeChargeType(""));
    REQUIRE_FALSE(laptop_powerctl::activeChargeType("Fast [broken"));
}

TEST_CASE("status finds AC and battery supplies by type") {
    const auto text = captureStatusJson("tests/fixtures/sys_type");
    REQUIRE(text.find("\"source\":\"ac\"") != std::string::npos);
    REQUIRE(text.find("\"capacity\":77") != std::string::npos);
    REQUIRE(text.find("\"state\":\"Discharging\"") != std::string::npos);
}

TEST_CASE("status finds a battery source through the supply type") {
    const auto text = captureStatusJson("tests/fixtures/sys_type_bat");
    REQUIRE(text.find("\"source\":\"battery\"") != std::string::npos);
    REQUIRE(text.find("\"capacity\":42") != std::string::npos);
}

TEST_CASE("status reports the gpu power state and method") {
    const auto text = captureStatusJson("tests/fixtures/sys_type");
    REQUIRE(text.find("\"gpu\":{\"state\":\"none\",\"power\":\"unknown\",\"method\":\"none\"}") !=
            std::string::npos);
    REQUIRE(text.find("\"power_state\"") == std::string::npos);
}

TEST_CASE("human status hides the sysfs charge type") {
    const auto text = captureStatus("tests/fixtures/sys_type", laptop_powerctl::Config{}, false);
    REQUIRE(text.find("charge_type") == std::string::npos);
}

TEST_CASE("human status merges the gpu state, power and method") {
    auto config = laptop_powerctl::Config{};
    config.gpuOffMethod = "acpi";
    const auto text = captureStatus("tests/fixtures/sys_gpu_unloaded", config, false);
    REQUIRE(text.find("gpu: ") != std::string::npos);
    REQUIRE(text.find("  ├── power: D3cold") != std::string::npos);
    REQUIRE(text.find("  └── method: acpi") != std::string::npos);
    REQUIRE(text.find("(D3cold, method acpi)") == std::string::npos);
    REQUIRE(text.find("power_state:") == std::string::npos);
    REQUIRE(text.find("\nmethod:") == std::string::npos);
}
