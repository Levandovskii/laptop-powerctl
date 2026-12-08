#include "laptop-powerctl/pm.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <format>
#include <grp.h>
#include <print>
#include <string>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include "laptop-powerctl/exec.hpp"
#include "laptop-powerctl/log.hpp"
#include "laptop-powerctl/paths.hpp"
#include "laptop-powerctl/sysfs.hpp"

namespace laptop_powerctl {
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
    .sysfsPath = "",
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

}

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

std::optional<std::filesystem::path> findUsbCharging(const std::filesystem::path& sysfsRoot);

bool pmKnobAvailable(const std::filesystem::path& sysfsRoot, std::string_view key) {
    for (const auto& knob : KNOBS) {
        if (knob.key != key)
            continue;
        if (knob.sysfsPath.empty())
            return findUsbCharging(sysfsRoot).has_value();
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

bool isActionNameChar(char symbol) {
    return (symbol >= 'a' && symbol <= 'z') || (symbol >= '0' && symbol <= '9') || symbol == '_';
}

std::optional<std::filesystem::path> findUsbCharging(const std::filesystem::path& sysfsRoot) {
    const auto devices = sysfsRoot / "bus/platform/devices";
    std::error_code error;
    std::filesystem::directory_iterator iterator{devices, error};
    if (error)
        return std::nullopt;
    std::vector<std::filesystem::path> matches;
    for (const auto& entry : iterator) {
        std::error_code existsError;
        if (!std::filesystem::exists(entry.path() / "usb_charging", existsError))
            continue;
        matches.push_back(std::filesystem::path{"bus/platform/devices"} / entry.path().filename() /
                          "usb_charging");
    }
    if (matches.empty())
        return std::nullopt;
    std::ranges::sort(matches);
    if (matches.size() > 1)
        logWarn("multiple usb_charging nodes found; using {}", matches.front().string());
    return matches.front();
}

void sanitizeEnvironment() {
    clearenv();
    setenv("PATH", "/usr/sbin:/sbin:/usr/bin:/bin", 1);
    setenv("HOME", "/root", 1);
    setenv("LANG", "C", 1);
    setenv("LC_ALL", "C", 1);
    const int changed = chdir("/");
    (void)changed;
    umask(022);
}

bool callerAllowed() {
    if (getuid() == 0)
        return true;
    std::array<gid_t, NGROUPS_MAX> memberships{};
    const int count = getgroups(static_cast<int>(memberships.size()), memberships.data());
    for (const char* name : {"wheel", "sudo"}) {
        const struct group* target = getgrnam(name);
        if (target == nullptr)
            continue;
        if (getgid() == target->gr_gid)
            return true;
        for (int index = 0; index < count; ++index) {
            if (memberships[index] == target->gr_gid)
                return true;
        }
    }
    return false;
}

std::expected<void, Error> helperGpuRuntimePm(const GpuPaths& paths, bool automatic) {
    const auto device = gpuDetect(paths);
    if (!device)
        return std::unexpected(device.error());
    if (device->pciPath.empty())
        return std::unexpected(Error::NotFound);
    const auto control = device->pciPath / "power/control";
    return writeSysfs(paths.sysfsRoot, control.string(), automatic ? "auto" : "on");
}

std::expected<void, Error> helperPpdAction(std::string_view name, bool enable) {
    if (name.empty() || name.size() > 32)
        return std::unexpected(Error::Invalid);
    if (std::ranges::any_of(name, [](char symbol) { return !isActionNameChar(symbol); }))
        return std::unexpected(Error::Invalid);
    const std::vector<std::string> args{
        "powerprofilesctl",
        "configure-action",
        enable ? "--enable" : "--disable",
        std::string{name},
    };
    if (runCommandInherit(args, std::chrono::milliseconds{10000}) != 0)
        return std::unexpected(Error::Spawn);
    return {};
}

namespace {

constexpr int UNLOAD_ATTEMPTS{15};
constexpr auto UNLOAD_PAUSE = std::chrono::milliseconds{200};

std::optional<std::string> removeModule(const std::filesystem::path& sysfsRoot,
                                        const std::string& name) {
    if (!sysfsExists(sysfsRoot, "module/" + name))
        return std::nullopt;
    int lastError{0};
    for (int attempt = 0; attempt < UNLOAD_ATTEMPTS; ++attempt) {
        if (syscall(SYS_delete_module, name.c_str(), O_NONBLOCK) == 0)
            return std::nullopt;
        lastError = errno;
        if (lastError == ENOENT)
            return std::nullopt;
        if (lastError != EWOULDBLOCK && lastError != EBUSY)
            break;
        std::this_thread::sleep_for(UNLOAD_PAUSE);
    }
    return std::format("{}: {}", name, std::strerror(lastError));
}

}

std::expected<void, Error> helperGpuOff(const GpuPaths& paths) {
    if (gpuStateOf(paths) == GpuState::Unloaded)
        return {};
    const auto busy = gpuBusyPids(paths);
    if (!busy)
        return std::unexpected(busy.error());
    if (!busy->empty()) {
        std::string pids;
        for (const auto pid : *busy) {
            if (!pids.empty())
                pids += ' ';
            pids += std::to_string(pid);
        }
        std::println(stderr, "dGPU busy, pids: {}", pids);
        return std::unexpected(Error::Busy);
    }
    std::vector<std::string> failures;
    for (const auto& name : unloadOrder()) {
        if (auto failure = removeModule(paths.sysfsRoot, name))
            failures.push_back(*failure);
    }
    if (failures.empty())
        return {};
    for (const auto& failure : failures)
        std::println(stderr, "cannot unload {}", failure);
    std::println(stderr,
                 "hint: check `laptop-powerctl gpu status` for holders; if no process is listed, "
                 "the driver is stuck and a reboot is required");
    return std::unexpected(Error::Busy);
}

std::expected<void, Error> helperGpuOn(const GpuPaths& paths) {
    for (const auto& name : loadOrder()) {
        if (sysfsExists(paths.sysfsRoot, "module/" + name))
            continue;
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
        std::string path{knob.sysfsPath};
        if (path.empty()) {
            const auto found = findUsbCharging(sysfsRoot);
            if (!found)
                return std::unexpected(Error::NotFound);
            path = found->string();
        }
        const auto result = writeSysfs(sysfsRoot, path, value);
        if (!result) {
            std::println(stderr, "cannot write {}", path);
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

}
