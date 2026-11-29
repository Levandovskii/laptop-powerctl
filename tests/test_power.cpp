#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include "niri-powerctl/power.hpp"

namespace {

const std::filesystem::path FIXTURES{"tests/fixtures"};

struct PathGuard {
    std::string saved;

    explicit PathGuard(std::string replacement) {
        if (const char* current = std::getenv("PATH"); current != nullptr)
            saved = current;
        setenv("PATH", replacement.c_str(), 1);
    }

    ~PathGuard() {
        if (!saved.empty())
            setenv("PATH", saved.c_str(), 1);
    }
};

}

TEST_CASE("power source from sysfs") {
    REQUIRE(niri_powerctl::powerSourceOf(FIXTURES / "sys") == niri_powerctl::PowerSource::Ac);
    REQUIRE(niri_powerctl::powerSourceOf(FIXTURES / "sys_bat") ==
            niri_powerctl::PowerSource::Battery);
    REQUIRE(niri_powerctl::powerSourceOf(FIXTURES / "empty") ==
            niri_powerctl::PowerSource::Unknown);
}

TEST_CASE("profile per source") {
    const auto config = niri_powerctl::loadConfig({}).value();
    REQUIRE(niri_powerctl::profileFor(config, niri_powerctl::PowerSource::Ac) == "balanced");
    REQUIRE(niri_powerctl::profileFor(config, niri_powerctl::PowerSource::Battery) ==
            "power-saver");
    REQUIRE(niri_powerctl::profileFor(config, niri_powerctl::PowerSource::Unknown) == "balanced");
}

TEST_CASE("dry run succeeds without powerprofilesctl") {
    const PathGuard guard{"/nonexistent"};
    const auto config = niri_powerctl::loadConfig({}).value();
    REQUIRE(
        niri_powerctl::applyProfile(config, niri_powerctl::PowerSource::Battery, true).has_value());
}

TEST_CASE("missing powerprofilesctl is reported") {
    const PathGuard guard{"/nonexistent"};
    setenv("NIRI_POWERCTL_HELPER", "/nonexistent/niri-powerctl-helper", 1);
    const auto config = niri_powerctl::loadConfig({}).value();
    const auto result = niri_powerctl::applyProfile(config, niri_powerctl::PowerSource::Ac, false);
    unsetenv("NIRI_POWERCTL_HELPER");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == niri_powerctl::Error::Spawn);
}

TEST_CASE("eco session unloads the gpu regardless of the source") {
    auto config = niri_powerctl::loadConfig({}).value();
    REQUIRE(niri_powerctl::powerShouldUnloadGpu(config, true));
    REQUIRE_FALSE(niri_powerctl::powerShouldUnloadGpu(config, false));
    config.gpuEco = false;
    REQUIRE_FALSE(niri_powerctl::powerShouldUnloadGpu(config, true));
}

namespace {

struct TempHome {
    std::filesystem::path path;

    TempHome() {
        path = std::filesystem::temp_directory_path() / "niri-powerctl-apply-order";
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path / ".config" / "niri");
        std::ofstream{path / ".config" / "niri" / "power-mode.kdl"}
            << "debug {\n    ignore-drm-device \"/dev/dri/card1\"\n}\n";
    }

    ~TempHome() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

}

TEST_CASE("apply policy continues after a profile failure") {
    const TempHome home;
    const auto helper = home.path / "helper";
    const auto log = home.path / "calls.log";
    {
        std::ofstream file{helper};
        file << "#!/bin/sh\n"
                "echo \"$@\" >> \"$LOGFILE\"\n"
                "case \"$1\" in\n"
                "  profile-set) exit 1 ;;\n"
                "esac\n"
                "exit 0\n";
    }
    std::filesystem::permissions(helper, std::filesystem::perms::owner_all);
    const PathGuard pathGuard{"/nonexistent"};
    setenv("NIRI_POWERCTL_HELPER", helper.c_str(), 1);
    setenv("LOGFILE", log.c_str(), 1);
    setenv("HOME", home.path.c_str(), 1);
    unsetenv("NIRI_SOCKET");

    auto config = niri_powerctl::loadConfig({}).value();
    config.notify = false;
    const auto result = niri_powerctl::applyPolicy(
        config, "tests/fixtures/sys_pm", niri_powerctl::PowerSource::Ac, false);
    unsetenv("NIRI_POWERCTL_HELPER");
    unsetenv("LOGFILE");
    unsetenv("HOME");

    REQUIRE_FALSE(result.has_value());
    std::ifstream calls{log};
    std::string line;
    std::string everything;
    while (std::getline(calls, line))
        everything += line + "\n";
    REQUIRE(everything.find("pm-set audio_power_save") != std::string::npos);
}

TEST_CASE("source names") {
    REQUIRE(niri_powerctl::sourceName(niri_powerctl::PowerSource::Ac) == "ac");
    REQUIRE(niri_powerctl::sourceName(niri_powerctl::PowerSource::Battery) == "battery");
    REQUIRE(niri_powerctl::sourceName(niri_powerctl::PowerSource::Unknown) == "unknown");
}

TEST_CASE("mode for notifications is resolved or auto") {
    niri_powerctl::Config config;
    config.acMode = "1920x1080@144.000";
    config.batteryMode = "1920x1080@60.000";
    REQUIRE(niri_powerctl::modeForSource(config, niri_powerctl::PowerSource::Ac) ==
            "1920x1080@144.000");
    REQUIRE(niri_powerctl::modeForSource(config, niri_powerctl::PowerSource::Battery) ==
            "1920x1080@60.000");

    niri_powerctl::Config empty;
    unsetenv("NIRI_SOCKET");
    REQUIRE(niri_powerctl::modeForSource(empty, niri_powerctl::PowerSource::Ac) == "auto");
}
