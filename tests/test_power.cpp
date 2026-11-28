#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <filesystem>
#include <string>

#include "npowerctl/power.hpp"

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

} // namespace

TEST_CASE("power source from sysfs") {
    REQUIRE(npowerctl::powerSourceOf(FIXTURES / "sys") == npowerctl::PowerSource::Ac);
    REQUIRE(npowerctl::powerSourceOf(FIXTURES / "sys_bat") == npowerctl::PowerSource::Battery);
    REQUIRE(npowerctl::powerSourceOf(FIXTURES / "empty") == npowerctl::PowerSource::Unknown);
}

TEST_CASE("profile per source") {
    const auto config = npowerctl::loadConfig({}).value();
    REQUIRE(npowerctl::profileFor(config, npowerctl::PowerSource::Ac) == "balanced");
    REQUIRE(npowerctl::profileFor(config, npowerctl::PowerSource::Battery) == "power-saver");
    REQUIRE(npowerctl::profileFor(config, npowerctl::PowerSource::Unknown) == "balanced");
}

TEST_CASE("dry run succeeds without powerprofilesctl") {
    const PathGuard guard{"/nonexistent"};
    const auto config = npowerctl::loadConfig({}).value();
    REQUIRE(npowerctl::applyProfile(config, npowerctl::PowerSource::Battery, true).has_value());
}

TEST_CASE("missing powerprofilesctl is reported") {
    const PathGuard guard{"/nonexistent"};
    setenv("NPOWERCTL_HELPER", "/nonexistent/niri-powerctl-helper", 1);
    const auto config = npowerctl::loadConfig({}).value();
    const auto result = npowerctl::applyProfile(config, npowerctl::PowerSource::Ac, false);
    unsetenv("NPOWERCTL_HELPER");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == npowerctl::Error::Spawn);
}

TEST_CASE("eco session unloads the gpu regardless of the source") {
    auto config = npowerctl::loadConfig({}).value();
    REQUIRE(npowerctl::powerShouldUnloadGpu(config, true));
    REQUIRE_FALSE(npowerctl::powerShouldUnloadGpu(config, false));
    config.gpuEco = false;
    REQUIRE_FALSE(npowerctl::powerShouldUnloadGpu(config, true));
}

namespace {

struct TempHome {
    std::filesystem::path path;

    TempHome() {
        path = std::filesystem::temp_directory_path() / "npowerctl-apply-order";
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
    setenv("NPOWERCTL_HELPER", helper.c_str(), 1);
    setenv("LOGFILE", log.c_str(), 1);
    setenv("HOME", home.path.c_str(), 1);
    unsetenv("NIRI_SOCKET");

    auto config = npowerctl::loadConfig({}).value();
    config.notify = false;
    const auto result =
        npowerctl::applyPolicy(config, "tests/fixtures/sys_pm", npowerctl::PowerSource::Ac, false);
    unsetenv("NPOWERCTL_HELPER");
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
    REQUIRE(npowerctl::sourceName(npowerctl::PowerSource::Ac) == "ac");
    REQUIRE(npowerctl::sourceName(npowerctl::PowerSource::Battery) == "battery");
    REQUIRE(npowerctl::sourceName(npowerctl::PowerSource::Unknown) == "unknown");
}
