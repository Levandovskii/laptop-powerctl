#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

#include "niri-powerctl/power.hpp"
#include "niri-powerctl/sysfs.hpp"

namespace {

const std::filesystem::path FIXTURES{"tests/fixtures"};

std::filesystem::path uniqueTempDir(std::string_view prefix) {
    const auto pattern =
        (std::filesystem::temp_directory_path() / (std::string{prefix} + "-XXXXXX")).string();
    std::vector<char> buffer(pattern.begin(), pattern.end());
    buffer.push_back('\0');
    const char* created = ::mkdtemp(buffer.data());
    if (created == nullptr)
        return {};
    return std::filesystem::path{created};
}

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

TEST_CASE("power supplies are found by type") {
    const auto mains = niri_powerctl::findPowerSupply(FIXTURES / "sys_type", "Mains");
    REQUIRE(mains.has_value());
    REQUIRE(*mains == std::filesystem::path{"class/power_supply/AC"});
    const auto battery = niri_powerctl::findPowerSupply(FIXTURES / "sys_type", "Battery");
    REQUIRE(battery.has_value());
    REQUIRE(*battery == std::filesystem::path{"class/power_supply/BAT1"});
    REQUIRE(niri_powerctl::powerSourceOf(FIXTURES / "sys_type") == niri_powerctl::PowerSource::Ac);
    REQUIRE(niri_powerctl::powerSourceOf(FIXTURES / "sys_type_bat") ==
            niri_powerctl::PowerSource::Battery);
    const auto capacity =
        niri_powerctl::readSysfs(FIXTURES / "sys_type", (*battery / "capacity").string());
    REQUIRE(capacity.has_value());
    REQUIRE(*capacity == "77");
}

TEST_CASE("power supplies without a type are not guessed") {
    REQUIRE_FALSE(niri_powerctl::findPowerSupply(FIXTURES / "sys_notype", "Mains").has_value());
    REQUIRE(niri_powerctl::powerSourceOf(FIXTURES / "sys_notype") ==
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

TEST_CASE("gpu unloading follows GPU_ECO and the power source") {
    auto config = niri_powerctl::loadConfig({}).value();
    REQUIRE(niri_powerctl::powerShouldUnloadGpu(config, niri_powerctl::PowerSource::Battery));
    REQUIRE_FALSE(niri_powerctl::powerShouldUnloadGpu(config, niri_powerctl::PowerSource::Ac));
    REQUIRE_FALSE(niri_powerctl::powerShouldUnloadGpu(config, niri_powerctl::PowerSource::Unknown));
    config.gpuEco = false;
    REQUIRE_FALSE(niri_powerctl::powerShouldUnloadGpu(config, niri_powerctl::PowerSource::Battery));
    REQUIRE_FALSE(niri_powerctl::powerShouldUnloadGpu(config, niri_powerctl::PowerSource::Ac));
    REQUIRE_FALSE(niri_powerctl::powerShouldUnloadGpu(config, niri_powerctl::PowerSource::Unknown));
}

namespace {

struct TempHome {
    std::filesystem::path path;

    TempHome() {
        path = uniqueTempDir("niri-powerctl-apply-order");
        if (path.empty())
            path = std::filesystem::temp_directory_path() /
                   ("niri-powerctl-apply-order-" + std::to_string(::getpid()));
        std::filesystem::create_directories(path / ".config");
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

namespace {

struct ApplyTree {
    std::filesystem::path root;
    std::filesystem::path sysfs;
    std::filesystem::path configHome;
    std::filesystem::path bin;
    std::filesystem::path helper;
    std::filesystem::path calls;
    std::filesystem::path notifyLog;

    explicit ApplyTree(bool loadSucceeds) {
        root = uniqueTempDir("niri-powerctl-partial-gpu");
        if (root.empty())
            root = std::filesystem::temp_directory_path() /
                   ("niri-powerctl-partial-gpu-" + std::to_string(::getpid()));
        std::filesystem::create_directories(root);
        sysfs = root / "sys";
        configHome = root / "config";
        bin = root / "bin";
        std::filesystem::create_directories(sysfs / "module/nvidia");
        std::filesystem::create_directories(configHome);
        std::filesystem::create_directories(bin);
        helper = root / "helper";
        calls = root / "calls.log";
        notifyLog = root / "notify.log";
        const std::string gpuOn =
            loadSucceeds ? "mkdir -p \"$SYSDIR/module/nvidia_drm\"" : "exit 1";
        {
            std::ofstream file{helper};
            file << "#!/bin/sh\n"
                    "echo \"$@\" >> \"$CALLS\"\n"
                    "case \"$1\" in\n"
                    "  gpu-on) "
                 << gpuOn
                 << " ;;\n"
                    "esac\n"
                    "exit 0\n";
        }
        std::filesystem::permissions(helper, std::filesystem::perms::owner_all);
        const auto notifySend = bin / "notify-send";
        {
            std::ofstream file{notifySend};
            file << "#!/bin/sh\n"
                    "echo \"$@\" >> \"$NOTIFY_LOG\"\n";
        }
        std::filesystem::permissions(notifySend, std::filesystem::perms::owner_all);
    }

    ~ApplyTree() {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }
};

std::string readText(const std::filesystem::path& path) {
    std::ifstream file{path};
    std::string line;
    std::string everything;
    while (std::getline(file, line))
        everything += line + "\n";
    return everything;
}

}

TEST_CASE("unloading is not requested on ac so a partial nvidia stack is completed") {
    ApplyTree tree{true};
    setenv("NIRI_POWERCTL_HELPER", tree.helper.c_str(), 1);
    setenv("CALLS", tree.calls.c_str(), 1);
    setenv("SYSDIR", tree.sysfs.c_str(), 1);
    setenv("XDG_CONFIG_HOME", tree.configHome.c_str(), 1);
    unsetenv("NIRI_SOCKET");

    auto config = niri_powerctl::loadConfig({}).value();
    config.notify = false;
    const auto result =
        niri_powerctl::applyPolicy(config, tree.sysfs, niri_powerctl::PowerSource::Ac, false);
    unsetenv("NIRI_POWERCTL_HELPER");
    unsetenv("CALLS");
    unsetenv("SYSDIR");
    unsetenv("XDG_CONFIG_HOME");

    REQUIRE(result.has_value());
    REQUIRE(readText(tree.calls).find("gpu-on") != std::string::npos);
    REQUIRE(std::filesystem::exists(tree.sysfs / "module/nvidia_drm"));
}

TEST_CASE("gpu failure suppresses the success notification") {
    ApplyTree tree{false};
    const PathGuard pathGuard{tree.bin.string()};
    setenv("NIRI_POWERCTL_HELPER", tree.helper.c_str(), 1);
    setenv("CALLS", tree.calls.c_str(), 1);
    setenv("SYSDIR", tree.sysfs.c_str(), 1);
    setenv("NOTIFY_LOG", tree.notifyLog.c_str(), 1);
    setenv("XDG_CONFIG_HOME", tree.configHome.c_str(), 1);
    unsetenv("NIRI_SOCKET");

    auto config = niri_powerctl::loadConfig({}).value();
    config.notify = true;
    const auto result =
        niri_powerctl::applyPolicy(config, tree.sysfs, niri_powerctl::PowerSource::Ac, false);
    const auto calls = readText(tree.calls);
    const bool notified = std::filesystem::exists(tree.notifyLog);
    unsetenv("NIRI_POWERCTL_HELPER");
    unsetenv("CALLS");
    unsetenv("SYSDIR");
    unsetenv("NOTIFY_LOG");
    unsetenv("XDG_CONFIG_HOME");

    REQUIRE_FALSE(result.has_value());
    REQUIRE(calls.find("gpu-on") != std::string::npos);
    REQUIRE_FALSE(notified);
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
