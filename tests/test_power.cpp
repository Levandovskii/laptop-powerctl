#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

#include "laptop-powerctl/power.hpp"
#include "laptop-powerctl/sysfs.hpp"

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
    REQUIRE(laptop_powerctl::powerSourceOf(FIXTURES / "sys") == laptop_powerctl::PowerSource::Ac);
    REQUIRE(laptop_powerctl::powerSourceOf(FIXTURES / "sys_bat") ==
            laptop_powerctl::PowerSource::Battery);
    REQUIRE(laptop_powerctl::powerSourceOf(FIXTURES / "empty") ==
            laptop_powerctl::PowerSource::Unknown);
}

TEST_CASE("power supplies are found by type") {
    const auto mains = laptop_powerctl::findPowerSupply(FIXTURES / "sys_type", "Mains");
    REQUIRE(mains.has_value());
    REQUIRE(*mains == std::filesystem::path{"class/power_supply/AC"});
    const auto battery = laptop_powerctl::findPowerSupply(FIXTURES / "sys_type", "Battery");
    REQUIRE(battery.has_value());
    REQUIRE(*battery == std::filesystem::path{"class/power_supply/BAT1"});
    REQUIRE(laptop_powerctl::powerSourceOf(FIXTURES / "sys_type") ==
            laptop_powerctl::PowerSource::Ac);
    REQUIRE(laptop_powerctl::powerSourceOf(FIXTURES / "sys_type_bat") ==
            laptop_powerctl::PowerSource::Battery);
    const auto capacity =
        laptop_powerctl::readSysfs(FIXTURES / "sys_type", (*battery / "capacity").string());
    REQUIRE(capacity.has_value());
    REQUIRE(*capacity == "77");
}

TEST_CASE("usb-c supplies count as ac") {
    REQUIRE(laptop_powerctl::powerSourceOf(FIXTURES / "sys_type_usb") ==
            laptop_powerctl::PowerSource::Ac);
}

TEST_CASE("power supplies without a type are not guessed") {
    REQUIRE_FALSE(laptop_powerctl::findPowerSupply(FIXTURES / "sys_notype", "Mains").has_value());
    REQUIRE(laptop_powerctl::powerSourceOf(FIXTURES / "sys_notype") ==
            laptop_powerctl::PowerSource::Unknown);
}

TEST_CASE("profile per source") {
    const auto config = laptop_powerctl::loadConfig({}).value();
    REQUIRE(laptop_powerctl::profileFor(config, laptop_powerctl::PowerSource::Ac) == "balanced");
    REQUIRE(laptop_powerctl::profileFor(config, laptop_powerctl::PowerSource::Battery) ==
            "power-saver");
    REQUIRE(laptop_powerctl::profileFor(config, laptop_powerctl::PowerSource::Unknown) ==
            "balanced");
}

TEST_CASE("dry run succeeds without powerprofilesctl") {
    const PathGuard guard{"/nonexistent"};
    const auto config = laptop_powerctl::loadConfig({}).value();
    REQUIRE(laptop_powerctl::applyProfile(config, laptop_powerctl::PowerSource::Battery, true)
                .has_value());
}

TEST_CASE("missing powerprofilesctl is reported") {
    const PathGuard guard{"/nonexistent"};
    setenv("LAPTOP_POWERCTL_HELPER", "/nonexistent/laptop-powerctl-helper", 1);
    const auto config = laptop_powerctl::loadConfig({}).value();
    const auto result =
        laptop_powerctl::applyProfile(config, laptop_powerctl::PowerSource::Ac, false);
    unsetenv("LAPTOP_POWERCTL_HELPER");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Spawn);
}

TEST_CASE("gpu action follows the configuration and the power source") {
    auto config = laptop_powerctl::loadConfig({}).value();
    REQUIRE(laptop_powerctl::gpuActionFor(config, laptop_powerctl::PowerSource::Ac) ==
            laptop_powerctl::GpuAction::Keep);
    REQUIRE(laptop_powerctl::gpuActionFor(config, laptop_powerctl::PowerSource::Battery) ==
            laptop_powerctl::GpuAction::Keep);
    REQUIRE(laptop_powerctl::gpuActionFor(config, laptop_powerctl::PowerSource::Unknown) ==
            laptop_powerctl::GpuAction::Keep);

    config.acGpu = "on";
    config.batteryGpu = "off";
    REQUIRE(laptop_powerctl::gpuActionFor(config, laptop_powerctl::PowerSource::Ac) ==
            laptop_powerctl::GpuAction::On);
    REQUIRE(laptop_powerctl::gpuActionFor(config, laptop_powerctl::PowerSource::Battery) ==
            laptop_powerctl::GpuAction::Off);
    REQUIRE(laptop_powerctl::gpuActionFor(config, laptop_powerctl::PowerSource::Unknown) ==
            laptop_powerctl::GpuAction::Keep);

    config.acGpu = "off";
    config.batteryGpu = "on";
    REQUIRE(laptop_powerctl::gpuActionFor(config, laptop_powerctl::PowerSource::Ac) ==
            laptop_powerctl::GpuAction::Off);
    REQUIRE(laptop_powerctl::gpuActionFor(config, laptop_powerctl::PowerSource::Battery) ==
            laptop_powerctl::GpuAction::On);

    config.acGpu = "keep";
    config.batteryGpu = "keep";
    REQUIRE(laptop_powerctl::gpuActionFor(config, laptop_powerctl::PowerSource::Ac) ==
            laptop_powerctl::GpuAction::Keep);
    REQUIRE(laptop_powerctl::gpuActionFor(config, laptop_powerctl::PowerSource::Battery) ==
            laptop_powerctl::GpuAction::Keep);

    REQUIRE(laptop_powerctl::gpuActionName(laptop_powerctl::GpuAction::On) == "on");
    REQUIRE(laptop_powerctl::gpuActionName(laptop_powerctl::GpuAction::Off) == "off");
    REQUIRE(laptop_powerctl::gpuActionName(laptop_powerctl::GpuAction::Keep) == "keep");
}

namespace {

struct TempHome {
    std::filesystem::path path;

    TempHome() {
        path = uniqueTempDir("laptop-powerctl-apply-order");
        if (path.empty())
            path = std::filesystem::temp_directory_path() /
                   ("laptop-powerctl-apply-order-" + std::to_string(::getpid()));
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
    setenv("LAPTOP_POWERCTL_HELPER", helper.c_str(), 1);
    setenv("LOGFILE", log.c_str(), 1);
    setenv("HOME", home.path.c_str(), 1);
    unsetenv("NIRI_SOCKET");

    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    const auto result = laptop_powerctl::applyPolicy(
        config, "tests/fixtures/sys_pm", laptop_powerctl::PowerSource::Ac, false);
    unsetenv("LAPTOP_POWERCTL_HELPER");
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
    std::filesystem::path proc;

    explicit ApplyTree(bool loadSucceeds) {
        root = uniqueTempDir("laptop-powerctl-partial-gpu");
        if (root.empty())
            root = std::filesystem::temp_directory_path() /
                   ("laptop-powerctl-partial-gpu-" + std::to_string(::getpid()));
        std::filesystem::create_directories(root);
        proc = root / "proc";
        std::filesystem::create_directories(proc);
        setenv("LAPTOP_POWERCTL_PROC_ROOT", proc.c_str(), 1);
        sysfs = root / "sys";
        configHome = root / "config";
        bin = root / "bin";
        std::filesystem::create_directories(sysfs / "module/nvidia");
        const auto device = sysfs / "bus/pci/devices/0000:01:00.0";
        std::filesystem::create_directories(device / "firmware_node");
        std::ofstream{device / "vendor"} << "0x10de\n";
        std::ofstream{device / "class"} << "0x030000\n";
        std::ofstream{device / "boot_vga"} << "0\n";
        std::ofstream{device / "firmware_node/path"} << "\\_SB_.PC00.PEG1.PEGP\n";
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
        unsetenv("LAPTOP_POWERCTL_PROC_ROOT");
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

TEST_CASE("keep leaves the gpu untouched") {
    ApplyTree tree{true};
    setenv("LAPTOP_POWERCTL_HELPER", tree.helper.c_str(), 1);
    setenv("CALLS", tree.calls.c_str(), 1);
    setenv("SYSDIR", tree.sysfs.c_str(), 1);
    setenv("XDG_CONFIG_HOME", tree.configHome.c_str(), 1);
    unsetenv("NIRI_SOCKET");

    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    const auto result =
        laptop_powerctl::applyPolicy(config, tree.sysfs, laptop_powerctl::PowerSource::Ac, false);
    unsetenv("LAPTOP_POWERCTL_HELPER");
    unsetenv("CALLS");
    unsetenv("SYSDIR");
    unsetenv("XDG_CONFIG_HOME");

    REQUIRE(result.has_value());
    REQUIRE(readText(tree.calls).find("gpu-") == std::string::npos);
    REQUIRE(std::filesystem::exists(tree.sysfs / "module/nvidia"));
    REQUIRE_FALSE(std::filesystem::exists(tree.sysfs / "module/nvidia_drm"));
}

TEST_CASE("gpu failure suppresses the success notification") {
    ApplyTree tree{false};
    const PathGuard pathGuard{tree.bin.string()};
    setenv("LAPTOP_POWERCTL_HELPER", tree.helper.c_str(), 1);
    setenv("CALLS", tree.calls.c_str(), 1);
    setenv("SYSDIR", tree.sysfs.c_str(), 1);
    setenv("NOTIFY_LOG", tree.notifyLog.c_str(), 1);
    setenv("XDG_CONFIG_HOME", tree.configHome.c_str(), 1);
    unsetenv("NIRI_SOCKET");

    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = true;
    config.acGpu = "on";
    const auto result =
        laptop_powerctl::applyPolicy(config, tree.sysfs, laptop_powerctl::PowerSource::Ac, false);
    const bool notified = std::filesystem::exists(tree.notifyLog);
    unsetenv("LAPTOP_POWERCTL_HELPER");
    unsetenv("CALLS");
    unsetenv("SYSDIR");
    unsetenv("NOTIFY_LOG");
    unsetenv("XDG_CONFIG_HOME");

    REQUIRE_FALSE(result.has_value());
    REQUIRE_FALSE(notified);
}

TEST_CASE("source names") {
    REQUIRE(laptop_powerctl::sourceName(laptop_powerctl::PowerSource::Ac) == "ac");
    REQUIRE(laptop_powerctl::sourceName(laptop_powerctl::PowerSource::Battery) == "battery");
    REQUIRE(laptop_powerctl::sourceName(laptop_powerctl::PowerSource::Unknown) == "unknown");
}

namespace {

struct StreamCapture {
    std::filesystem::path path;
    int descriptor{-1};
    int saved{-1};

    explicit StreamCapture(int target) : descriptor{target} {
        static int counter = 0;
        path = std::filesystem::temp_directory_path() /
               ("laptop-powerctl-capture-" + std::to_string(::getpid()) + "-" +
                std::to_string(++counter) + ".log");
        std::fflush(nullptr);
        saved = ::dup(descriptor);
        const int file = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (file >= 0) {
            ::dup2(file, descriptor);
            ::close(file);
        }
    }

    ~StreamCapture() {
        std::fflush(nullptr);
        if (saved >= 0) {
            ::dup2(saved, descriptor);
            ::close(saved);
        }
        std::error_code error;
        std::filesystem::remove(path, error);
    }

    StreamCapture(const StreamCapture&) = delete;
    StreamCapture& operator=(const StreamCapture&) = delete;

    std::string text() const {
        std::fflush(nullptr);
        std::ifstream file{path};
        return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    }
};

struct HookTree {
    std::filesystem::path root;
    std::filesystem::path helper;
    std::filesystem::path calls;
    std::filesystem::path hooks;

    HookTree() {
        root = uniqueTempDir("laptop-powerctl-hook");
        if (root.empty())
            root = std::filesystem::temp_directory_path() /
                   ("laptop-powerctl-hook-" + std::to_string(::getpid()));
        std::filesystem::create_directories(root);
        helper = root / "helper";
        calls = root / "calls.log";
        hooks = root / "hooks.d";
        std::filesystem::create_directories(hooks);
        {
            std::ofstream file{helper};
            file << "#!/bin/sh\n"
                    "echo \"$@\" >> \"$LOGFILE\"\n"
                    "exit 0\n";
        }
        std::filesystem::permissions(helper, std::filesystem::perms::owner_all);
        setenv("LAPTOP_POWERCTL_HELPER", helper.c_str(), 1);
        setenv("LOGFILE", calls.c_str(), 1);
        setenv("XDG_CONFIG_HOME", root.c_str(), 1);
        setenv("LAPTOP_POWERCTL_HOOKS_DIR", hooks.c_str(), 1);
        unsetenv("NIRI_SOCKET");
    }

    ~HookTree() {
        unsetenv("LAPTOP_POWERCTL_HELPER");
        unsetenv("LOGFILE");
        unsetenv("XDG_CONFIG_HOME");
        unsetenv("LAPTOP_POWERCTL_HOOKS_DIR");
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }

    void addHook(const std::string& name, const std::string& body) {
        const auto path = hooks / name;
        std::ofstream file{path};
        file << "#!/bin/sh\n" << body;
        file.close();
        std::filesystem::permissions(path, std::filesystem::perms::owner_all);
    }

    HookTree(const HookTree&) = delete;
    HookTree& operator=(const HookTree&) = delete;
};

}

TEST_CASE("a failing gpu off marks the apply failed") {
    const HookTree tree;
    setenv("LAPTOP_POWERCTL_PROC_ROOT", "tests/fixtures/proc_empty", 1);
    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    config.batteryGpu = "off";
    const auto result = laptop_powerctl::applyPolicyWithUid(config,
                                                            "tests/fixtures/sys_gpu_unloaded",
                                                            laptop_powerctl::PowerSource::Battery,
                                                            false,
                                                            ::getuid());
    unsetenv("LAPTOP_POWERCTL_PROC_ROOT");

    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Spawn);
}

TEST_CASE("a policy dry run prints the brightness step") {
    const HookTree tree;
    const auto sysfs = tree.root / "sys-backlight";
    std::filesystem::create_directories(sysfs / "class/backlight/intel_backlight");
    std::ofstream{sysfs / "class/backlight/intel_backlight/brightness"} << "50\n";
    std::ofstream{sysfs / "class/backlight/intel_backlight/max_brightness"} << "100\n";
    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    config.acBrightness = "40";

    const StreamCapture capture{STDOUT_FILENO};
    const auto result = laptop_powerctl::applyPolicyWithUid(
        config, sysfs, laptop_powerctl::PowerSource::Ac, true, ::getuid());

    REQUIRE(result.has_value());
    REQUIRE(capture.text().find("would set brightness 40% on intel_backlight") !=
            std::string::npos);
    REQUIRE(readText(tree.calls).find("brightness-set") == std::string::npos);
}

TEST_CASE("the policy applies the brightness for the source") {
    const HookTree tree;
    const auto sysfs = tree.root / "sys-backlight";
    std::filesystem::create_directories(sysfs / "class/backlight/intel_backlight");
    std::ofstream{sysfs / "class/backlight/intel_backlight/brightness"} << "50\n";
    std::ofstream{sysfs / "class/backlight/intel_backlight/max_brightness"} << "100\n";
    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    config.acBrightness = "40";

    const auto result = laptop_powerctl::applyPolicyWithUid(
        config, sysfs, laptop_powerctl::PowerSource::Ac, false, ::getuid());

    REQUIRE(result.has_value());
    REQUIRE(readText(tree.calls).find("brightness-set intel_backlight 40") != std::string::npos);
}

TEST_CASE("a brightness failure marks the apply failed") {
    const HookTree tree;
    const auto sysfs = tree.root / "sys-no-backlight";
    std::filesystem::create_directories(sysfs / "module/snd_hda_intel/parameters");
    std::ofstream{sysfs / "module/snd_hda_intel/parameters/power_save"} << "0\n";
    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    config.acBrightness = "40";
    config.backlight = "intel_backlight";

    const auto result = laptop_powerctl::applyPolicyWithUid(
        config, sysfs, laptop_powerctl::PowerSource::Ac, false, ::getuid());

    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Spawn);
    REQUIRE(readText(tree.calls).find("pm-set audio_power_save 0") != std::string::npos);
}

TEST_CASE("a missing auto backlight is only a warning") {
    const HookTree tree;
    const auto sysfs = tree.root / "sys-no-auto-backlight";
    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    config.acBrightness = "40";
    REQUIRE(config.backlight.empty());

    const StreamCapture capture{STDERR_FILENO};
    const auto result = laptop_powerctl::applyPolicyWithUid(
        config, sysfs, laptop_powerctl::PowerSource::Ac, false, ::getuid());

    REQUIRE(result.has_value());
    REQUIRE(capture.text().find("skipping the brightness step") != std::string::npos);
    REQUIRE(readText(tree.calls).find("brightness-set") == std::string::npos);
}

TEST_CASE("a missing auto backlight passes a dry run") {
    const HookTree tree;
    const auto sysfs = tree.root / "sys-no-auto-backlight-dry";
    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    config.acBrightness = "40";

    const StreamCapture capture{STDERR_FILENO};
    const auto result = laptop_powerctl::applyPolicyWithUid(
        config, sysfs, laptop_powerctl::PowerSource::Ac, true, ::getuid());

    REQUIRE(result.has_value());
    REQUIRE(capture.text().find("skipping the brightness step") != std::string::npos);
    REQUIRE(capture.text().find("would set brightness") == std::string::npos);
}

namespace {

std::filesystem::path makeBatteryTree(const std::filesystem::path& root, bool endThreshold) {
    const auto sysfs = root / "sys-charge";
    const auto battery = sysfs / "class/power_supply/BAT1";
    std::filesystem::create_directories(battery);
    std::ofstream{battery / "type"} << "Battery\n";
    if (endThreshold)
        std::ofstream{battery / "charge_control_end_threshold"} << "100\n";
    return sysfs;
}

void addConservationTree(const std::filesystem::path& sysfs) {
    const auto platform = sysfs / "bus/platform/devices/VPC2004:00";
    std::filesystem::create_directories(platform);
    std::ofstream{platform / "conservation_mode"} << "0\n";
}

}

TEST_CASE("the policy applies the charge limit") {
    const HookTree tree;
    const auto sysfs = makeBatteryTree(tree.root, true);
    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    config.chargeLimit = "80";

    const auto result = laptop_powerctl::applyPolicyWithUid(
        config, sysfs, laptop_powerctl::PowerSource::Ac, false, ::getuid());

    REQUIRE(result.has_value());
    REQUIRE(readText(tree.calls).find("charge-set BAT1 80") != std::string::npos);
}

TEST_CASE("a policy dry run prints the charge limit") {
    const HookTree tree;
    const auto sysfs = makeBatteryTree(tree.root, true);
    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    config.chargeLimit = "80";

    const StreamCapture capture{STDOUT_FILENO};
    const auto result = laptop_powerctl::applyPolicyWithUid(
        config, sysfs, laptop_powerctl::PowerSource::Ac, true, ::getuid());

    REQUIRE(result.has_value());
    REQUIRE(capture.text().find("would set charge limit 80% on BAT1") != std::string::npos);
    REQUIRE(readText(tree.calls).find("charge-set") == std::string::npos);
}

TEST_CASE("a missing charge threshold only warns") {
    const HookTree tree;
    const auto sysfs = makeBatteryTree(tree.root, false);
    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    config.chargeLimit = "80";

    const StreamCapture capture{STDERR_FILENO};
    const auto result = laptop_powerctl::applyPolicyWithUid(
        config, sysfs, laptop_powerctl::PowerSource::Ac, false, ::getuid());

    REQUIRE(result.has_value());
    REQUIRE(capture.text().find("cannot apply the charge limit") != std::string::npos);
    REQUIRE(readText(tree.calls).find("charge-set") == std::string::npos);
    REQUIRE(readText(tree.calls).find("profile-set balanced") != std::string::npos);
}

TEST_CASE("the policy applies the conservation mode") {
    const HookTree tree;
    const auto sysfs = makeBatteryTree(tree.root, true);
    addConservationTree(sysfs);
    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    config.conservationMode = "on";

    const auto result = laptop_powerctl::applyPolicyWithUid(
        config, sysfs, laptop_powerctl::PowerSource::Ac, false, ::getuid());

    REQUIRE(result.has_value());
    REQUIRE(readText(tree.calls).find("conservation-set VPC2004:00 on") != std::string::npos);
    REQUIRE(readText(tree.calls).find("charge-set") == std::string::npos);
}

TEST_CASE("a policy dry run prints the conservation mode") {
    const HookTree tree;
    const auto sysfs = makeBatteryTree(tree.root, true);
    addConservationTree(sysfs);
    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    config.conservationMode = "off";

    const StreamCapture capture{STDOUT_FILENO};
    const auto result = laptop_powerctl::applyPolicyWithUid(
        config, sysfs, laptop_powerctl::PowerSource::Ac, true, ::getuid());

    REQUIRE(result.has_value());
    REQUIRE(capture.text().find("would set conservation mode off") != std::string::npos);
    REQUIRE(readText(tree.calls).find("conservation-set") == std::string::npos);
}

TEST_CASE("a missing conservation device only warns") {
    const HookTree tree;
    const auto sysfs = makeBatteryTree(tree.root, true);
    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    config.conservationMode = "on";

    const StreamCapture capture{STDERR_FILENO};
    const auto result = laptop_powerctl::applyPolicyWithUid(
        config, sysfs, laptop_powerctl::PowerSource::Ac, false, ::getuid());

    REQUIRE(result.has_value());
    REQUIRE(capture.text().find("cannot apply the conservation mode") != std::string::npos);
    REQUIRE(readText(tree.calls).find("conservation-set") == std::string::npos);
    REQUIRE(readText(tree.calls).find("profile-set balanced") != std::string::npos);
}

TEST_CASE("a missing charge threshold does not skip the conservation mode") {
    const HookTree tree;
    const auto sysfs = makeBatteryTree(tree.root, false);
    addConservationTree(sysfs);
    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    config.chargeLimit = "80";
    config.conservationMode = "on";

    const auto result = laptop_powerctl::applyPolicyWithUid(
        config, sysfs, laptop_powerctl::PowerSource::Ac, false, ::getuid());

    REQUIRE(result.has_value());
    REQUIRE(readText(tree.calls).find("charge-set") == std::string::npos);
    REQUIRE(readText(tree.calls).find("conservation-set VPC2004:00 on") != std::string::npos);
}

TEST_CASE("the hooks run after the knobs") {
    HookTree tree;
    tree.addHook("10-test.sh", "echo hook-ran >> \"$LOGFILE\"\n");
    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    const auto result = laptop_powerctl::applyPolicyWithUid(
        config, "tests/fixtures/sys_pm", laptop_powerctl::PowerSource::Ac, false, ::getuid());
    const auto calls = readText(tree.calls);

    REQUIRE(result.has_value());
    const auto profile = calls.find("profile-set balanced");
    const auto knob = calls.find("pm-set audio_power_save");
    const auto hook = calls.find("hook-ran");
    REQUIRE(profile != std::string::npos);
    REQUIRE(knob != std::string::npos);
    REQUIRE(hook != std::string::npos);
    REQUIRE(profile < hook);
    REQUIRE(knob < hook);
}

TEST_CASE("a failing hook marks the apply failed") {
    HookTree tree;
    tree.addHook("10-test.sh", "exit 7\n");
    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    const auto result = laptop_powerctl::applyPolicyWithUid(
        config, "tests/fixtures/sys_pm", laptop_powerctl::PowerSource::Ac, false, ::getuid());

    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Spawn);
    REQUIRE(readText(tree.calls).find("pm-set audio_power_save") != std::string::npos);
}

TEST_CASE("a dry run does not execute the hook") {
    HookTree tree;
    const auto sentinel = tree.root / "hook.sentinel";
    tree.addHook("10-test.sh", "touch " + sentinel.string() + "\n");
    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    const StreamCapture capture{STDOUT_FILENO};
    const auto result = laptop_powerctl::applyPolicyWithUid(
        config, "tests/fixtures/sys_pm", laptop_powerctl::PowerSource::Ac, true, ::getuid());

    REQUIRE(result.has_value());
    REQUIRE_FALSE(std::filesystem::exists(sentinel));
    REQUIRE(capture.text().find("would run hook: 10-test.sh") != std::string::npos);
}

TEST_CASE("root skips the hook") {
    HookTree tree;
    const auto sentinel = tree.root / "hook.sentinel";
    tree.addHook("10-test.sh", "touch " + sentinel.string() + "\n");
    auto config = laptop_powerctl::loadConfig({}).value();
    config.notify = false;
    const StreamCapture capture{STDERR_FILENO};
    const auto result = laptop_powerctl::applyPolicyWithUid(
        config, "tests/fixtures/sys_pm", laptop_powerctl::PowerSource::Ac, false, 0);

    REQUIRE(result.has_value());
    REQUIRE_FALSE(std::filesystem::exists(sentinel));
    REQUIRE(capture.text().find("hook=skipped (root)") != std::string::npos);
}
