#include "npowerctl/pm.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <climits>
#include <format>
#include <grp.h>
#include <print>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include "npowerctl/exec.hpp"
#include "npowerctl/log.hpp"
#include "npowerctl/paths.hpp"
#include "npowerctl/sysfs.hpp"

namespace npowerctl {
namespace {

constexpr std::string_view KEY_AUDIO{"audio_power_save"};
constexpr std::string_view KEY_WIFI{"wifi_power_save"};
constexpr std::string_view KEY_USB_CHARGING{"usb_charging"};
constexpr std::string_view KEY_USB_AUTOSUSPEND{"usb_autosuspend"};

constexpr PmKnob KNOB_AUDIO{
    .key = KEY_AUDIO,
    .sysfsPath = "module/snd_hda_intel/parameters/power_save",
};
constexpr PmKnob KNOB_WIFI{
    .key = KEY_WIFI,
    .sysfsPath = "module/iwlwifi/parameters/power_save",
};
constexpr PmKnob KNOB_USB_CHARGING{
    .key = KEY_USB_CHARGING,
    .sysfsPath = "bus/platform/devices/VPC2004:00/usb_charging",
};
constexpr std::array KNOBS{KNOB_AUDIO, KNOB_WIFI, KNOB_USB_CHARGING};

constexpr std::string_view MODPROBE{"/sbin/modprobe"};
constexpr auto MODPROBE_TIMEOUT = std::chrono::milliseconds{30000};

std::string join(const std::vector<std::string>& args) {
    std::string line;
    for (const auto& argument : args) {
        if (!line.empty())
            line += ' ';
        line += argument;
    }
    return line;
}

std::expected<void, Error> modprobeRun(const std::vector<std::string>& args) {
    if (runCommandInherit(args, MODPROBE_TIMEOUT) != 0)
        return std::unexpected(Error::Spawn);
    return {};
}

} // namespace

std::span<const PmKnob> pmKnobs() {
    return std::span<const PmKnob>{KNOBS};
}

std::expected<void, Error> helperProfileSet(std::string_view name) {
    if (name != "performance" && name != "balanced" && name != "power-saver")
        return std::unexpected(Error::Invalid);
    const std::vector<std::string> args{"powerprofilesctl", "set", std::string{name}};
    if (runCommandInherit(args, MODPROBE_TIMEOUT) != 0)
        return std::unexpected(Error::Spawn);
    return {};
}

bool pmValueAllowed(std::string_view key, std::string_view value) {
    if (key == KEY_AUDIO)
        return value.size() == 1 && std::isdigit(static_cast<unsigned char>(value.front())) != 0;
    if (key == KEY_WIFI)
        return value == "Y" || value == "N";
    if (key == KEY_USB_CHARGING)
        return value == "0" || value == "1";
    if (key == KEY_USB_AUTOSUSPEND)
        return value == "auto" || value == "on";
    return false;
}

std::optional<std::string>
pmValueFor(std::string_view key, const Config& config, PowerSource source) {
    const bool battery = source == PowerSource::Battery;
    if (key == KEY_AUDIO)
        return config.audioPowerSave ? std::optional<std::string>{battery ? "1" : "0"}
                                     : std::nullopt;
    if (key == KEY_WIFI)
        return config.wifiPowerSave ? std::optional<std::string>{battery ? "Y" : "N"}
                                    : std::nullopt;
    if (key == KEY_USB_CHARGING)
        return std::string{battery ? "0" : "1"};
    if (key == KEY_USB_AUTOSUSPEND)
        return config.usbAutosuspend ? std::optional<std::string>{battery ? "auto" : "on"}
                                     : std::nullopt;
    return std::nullopt;
}

bool pmKnobAvailable(const std::filesystem::path& sysfsRoot, std::string_view key) {
    for (const auto& knob : KNOBS) {
        if (knob.key == key)
            return sysfsExists(sysfsRoot, knob.sysfsPath);
    }
    if (key == KEY_USB_AUTOSUSPEND)
        return sysfsExists(sysfsRoot, "bus/usb/devices");
    return false;
}

std::expected<void, Error> pmApply(const Config& config,
                                   const std::filesystem::path& sysfsRoot,
                                   PowerSource source,
                                   bool dryRun) {
    const std::string helper = helperExecutable().string();
    for (const auto& knob : KNOBS) {
        const auto value = pmValueFor(knob.key, config, source);
        if (!value)
            continue;
        if (!pmKnobAvailable(sysfsRoot, knob.key)) {
            logInfo("skipping {}: sysfs path is absent", knob.key);
            continue;
        }
        const std::vector<std::string> args{helper, "pm-set", std::string{knob.key}, *value};
        if (dryRun) {
            std::println("would run: {}", join(args));
            continue;
        }
        if (runCommandInherit(args, DEFAULT_TIMEOUT) != 0)
            logWarn("failed to set {}={}", knob.key, *value);
    }
    const auto usbValue = pmValueFor(KEY_USB_AUTOSUSPEND, config, source);
    if (usbValue && pmKnobAvailable(sysfsRoot, KEY_USB_AUTOSUSPEND)) {
        const std::vector<std::string> args{helper, "usb-autosuspend", *usbValue};
        if (dryRun) {
            std::println("would run: {}", join(args));
        } else if (runCommandInherit(args, DEFAULT_TIMEOUT) != 0) {
            logWarn("failed to set usb autosuspend={}", *usbValue);
        }
    }
    return {};
}

bool callerAllowed() {
    if (getuid() == 0)
        return true;
    struct group* wheel = getgrnam("wheel");
    if (wheel == nullptr)
        return false;
    std::array<gid_t, NGROUPS_MAX> groups{};
    const int count = getgroups(static_cast<int>(groups.size()), groups.data());
    for (int index = 0; index < count; ++index) {
        if (groups[index] == wheel->gr_gid)
            return true;
    }
    return getgid() == wheel->gr_gid;
}

namespace {

std::expected<void, Error> removeModuleWithRetries(const std::string& name) {
    for (int attempt = 0; attempt < 10; ++attempt) {
        const std::vector<std::string> args{std::string{MODPROBE}, "-r", name};
        if (runCommand(args, std::chrono::milliseconds{3000}) == 0)
            return {};
        std::this_thread::sleep_for(std::chrono::milliseconds{200});
    }
    const auto refcnt = readSysfs(std::filesystem::path{"/sys"}, "module/" + name + "/refcnt");
    if (refcnt)
        std::println(stderr, "module {} still has refcnt {}", name, *refcnt);
    std::println(stderr, "cannot unload {}", name);
    return std::unexpected(Error::Spawn);
}

} // namespace

std::expected<void, Error> helperGpuOff(const GpuPaths& paths) {
    if (gpuStateOf(paths) == GpuState::Unloaded)
        return {};
    const auto busy = gpuBusyPids(paths);
    if (!busy.empty()) {
        std::string pids;
        for (const auto pid : busy) {
            if (!pids.empty())
                pids += ' ';
            pids += std::to_string(pid);
        }
        std::println(stderr, "dGPU busy, pids: {}", pids);
        return std::unexpected(Error::Busy);
    }
    for (const auto& name : unloadOrder()) {
        const auto result = removeModuleWithRetries(name);
        if (!result)
            return result;
    }
    return {};
}

std::expected<void, Error> helperGpuOn(const GpuPaths& paths) {
    if (gpuStateOf(paths) == GpuState::Loaded)
        return {};
    for (const auto& name : loadOrder()) {
        const auto result = modprobeRun({std::string{MODPROBE}, name});
        if (!result) {
            std::println(stderr, "cannot load {}", name);
            return result;
        }
    }
    return {};
}

std::expected<void, Error>
helperPmSet(const std::filesystem::path& sysfsRoot, std::string_view key, std::string_view value) {
    if (!pmValueAllowed(key, value))
        return std::unexpected(Error::Invalid);
    for (const auto& knob : KNOBS) {
        if (knob.key != key)
            continue;
        const auto result = writeSysfs(sysfsRoot, knob.sysfsPath, value);
        if (!result) {
            std::println(stderr, "cannot write {}", knob.sysfsPath);
            return result;
        }
        return {};
    }
    return std::unexpected(Error::Invalid);
}

std::expected<void, Error> helperUsbAutosuspend(const std::filesystem::path& sysfsRoot,
                                                bool autosuspend) {
    const std::string value = autosuspend ? "auto" : "on";
    const auto devices = sysfsRoot / "bus/usb/devices";
    std::error_code error;
    std::filesystem::directory_iterator iterator{devices, error};
    if (error)
        return {};
    bool failures{false};
    for (const auto& entry : iterator) {
        const auto relative =
            std::filesystem::path{"bus/usb/devices"} / entry.path().filename() / "power/control";
        if (!writeSysfs(sysfsRoot, relative.string(), value))
            failures = true;
    }
    return failures ? std::unexpected(Error::Io) : std::expected<void, Error>{};
}

} // namespace npowerctl
