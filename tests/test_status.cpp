#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <unistd.h>

#include "niri-powerctl/config.hpp"
#include "niri-powerctl/niri.hpp"
#include "niri-powerctl/status.hpp"

namespace {

std::string captureStatusJson(const std::filesystem::path& sysfsRoot) {
    const auto path = std::filesystem::temp_directory_path() /
                      ("niri-powerctl-status-" + std::to_string(::getpid()) + ".json");
    std::fflush(stdout);
    const int saved = ::dup(STDOUT_FILENO);
    const int descriptor = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (descriptor >= 0) {
        ::dup2(descriptor, STDOUT_FILENO);
        ::close(descriptor);
    }
    const auto config = niri_powerctl::loadConfig({}).value();
    unsetenv("NIRI_SOCKET");
    const auto result = niri_powerctl::printStatus(config, sysfsRoot, true);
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

}

TEST_CASE("active charge type is read from the bracket") {
    REQUIRE(niri_powerctl::activeChargeType("Fast [Standard] Long_Life") == "Standard");
    REQUIRE(niri_powerctl::activeChargeType("[Long_Life] Fast") == "Long_Life");
    REQUIRE(niri_powerctl::activeChargeType("Standard") == "Standard");
    REQUIRE_FALSE(niri_powerctl::activeChargeType(""));
    REQUIRE_FALSE(niri_powerctl::activeChargeType("Fast [broken"));
}

TEST_CASE("mode is formatted for humans") {
    niri_powerctl::OutputState state;
    state.mode = "2560x1600@165.019";
    state.refreshHz = 165.019;
    REQUIRE(niri_powerctl::formatMode(state) == "2560x1600 @ 165 Hz");

    state.mode = "2560x1600@60.008";
    state.refreshHz = 60.008;
    REQUIRE(niri_powerctl::formatMode(state) == "2560x1600 @ 60 Hz");

    niri_powerctl::OutputState empty;
    empty.modeLine = "2560x1600 @ 60.008 Hz";
    REQUIRE(niri_powerctl::formatMode(empty) == "2560x1600 @ 60.008 Hz");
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
