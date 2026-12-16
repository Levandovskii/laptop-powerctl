#include "laptop-powerctl/pm.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <format>
#include <grp.h>
#include <print>
#include <string>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <thread>
#include <tuple>
#include <unistd.h>
#include <vector>

#include "laptop-powerctl/acpi.hpp"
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

constexpr auto MODPROBE_TIMEOUT = std::chrono::milliseconds{30000};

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

void printPmPlan(std::string_view key, std::string_view value) {
    if (key == KEY_AUDIO)
        printPlan("would set audio power saving {}", value == "1" ? "on" : "off");
    else if (key == KEY_WIFI)
        printPlan("would set wifi power saving {}", value == "Y" ? "on" : "off");
    else
        printPlan("would set usb charging {}", value == "1" ? "on" : "off");
}

void applyPmKnob(const std::string& helper,
                 const Config& config,
                 const std::filesystem::path& sysfsRoot,
                 const PmKnob& knob,
                 PowerSource source,
                 bool dryRun) {
    const auto value = pmValueFor(knob.key, config, source);
    if (!value)
        return;
    if (!pmKnobAvailable(sysfsRoot, knob.key)) {
        logInfo("skipping {}: sysfs path is absent", knob.key);
        return;
    }
    const std::vector<std::string> args{helper, "pm-set", std::string{knob.key}, *value};
    if (dryRun) {
        printPmPlan(knob.key, *value);
        return;
    }
    if (runCommandInherit(args, DEFAULT_TIMEOUT) != 0)
        logWarn("failed to set {}={}", knob.key, *value);
}

void applyUsbAutosuspend(const std::string& helper,
                         const Config& config,
                         const std::filesystem::path& sysfsRoot,
                         PowerSource source,
                         bool dryRun) {
    const auto value = pmValueFor(KEY_USB_AUTOSUSPEND, config, source);
    if (value && pmKnobAvailable(sysfsRoot, KEY_USB_AUTOSUSPEND)) {
        const std::vector<std::string> args{helper, "usb-autosuspend", *value};
        if (dryRun) {
            printPlan("would set usb autosuspend {}", *value);
        } else if (runCommandInherit(args, DEFAULT_TIMEOUT) != 0) {
            logWarn("failed to set usb autosuspend={}", *value);
        }
        return;
    }
    if (value || dryRun)
        return;
    const auto statePath = gpuPathsDefault().runDir / "usb-autosuspend";
    std::error_code error;
    if (!std::filesystem::exists(statePath, error))
        return;
    const std::vector<std::string> args{helper, "usb-autosuspend-clear"};
    if (runCommandInherit(args, DEFAULT_TIMEOUT) != 0)
        logWarn("failed to clear the usb autosuspend state");
}

std::expected<void, Error> pmApply(const Config& config,
                                   const std::filesystem::path& sysfsRoot,
                                   PowerSource source,
                                   bool dryRun) {
    const std::string helper = helperExecutable().string();
    for (const auto& knob : KNOBS)
        applyPmKnob(helper, config, sysfsRoot, knob, source, dryRun);
    applyUsbAutosuspend(helper, config, sysfsRoot, source, dryRun);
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

std::expected<int, Error> helperLockAcquire(const std::filesystem::path& runDir,
                                            std::chrono::milliseconds timeout) {
    std::error_code error;
    std::filesystem::create_directories(runDir, error);
    if (error || ::chmod(runDir.c_str(), 0755) != 0)
        return std::unexpected(Error::Io);
    const auto path = runDir / "laptop-powerctl-helper.lock";
    const int descriptor = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (descriptor < 0)
        return std::unexpected(Error::Io);
    struct stat info{};
    if (::fstat(descriptor, &info) != 0 || !S_ISREG(info.st_mode) || info.st_uid != geteuid() ||
        ::fchmod(descriptor, 0600) != 0) {
        ::close(descriptor);
        return std::unexpected(Error::Io);
    }
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (::flock(descriptor, LOCK_EX | LOCK_NB) != 0) {
        if (errno != EWOULDBLOCK && errno != EINTR) {
            ::close(descriptor);
            return std::unexpected(Error::Io);
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            ::close(descriptor);
            return std::unexpected(Error::Busy);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    return descriptor;
}

std::expected<void, Error> helperGpuRuntimePm(const GpuPaths& paths, bool automatic) {
    const auto device = gpuDetect(paths);
    if (!device)
        return std::unexpected(device.error());
    if (device->pciPath.empty())
        return std::unexpected(Error::NotFound);
    const auto control = device->pciPath / "power/control";
    const auto written = writeSysfs(paths.sysfsRoot, control.string(), automatic ? "auto" : "on");
    if (!written)
        return written;
    if (const auto cleared = gpuOffRecordClear(paths); !cleared)
        logWarn("cannot clear the gpu off record: {}", describe(cleared.error()));
    return {};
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
constexpr auto POWER_POLL = std::chrono::milliseconds{50};
constexpr auto POWER_TIMEOUT = std::chrono::milliseconds{3000};
constexpr auto BRIDGE_TIMEOUT = std::chrono::milliseconds{1500};

std::string stuckModuleText(const std::string& name, const ModuleStatus& status) {
    return std::format("{} is stuck in the {} state; reboot required", name, status.state);
}

std::optional<std::string> removeModule(const GpuPaths& paths, const std::string& name) {
    if (!sysfsExists(paths.sysfsRoot, "module/" + name))
        return std::nullopt;
    int lastError{0};
    for (int attempt = 0; attempt < UNLOAD_ATTEMPTS; ++attempt) {
        if (const auto status = moduleStatus(paths.procRoot, name); status && moduleStuck(*status))
            return stuckModuleText(name, *status);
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

bool nvidiaModulePresent(const std::filesystem::path& sysfsRoot) {
    std::error_code error;
    std::filesystem::directory_iterator iterator{sysfsRoot / "module", error};
    if (error)
        return false;
    return std::ranges::any_of(iterator, [](const auto& entry) {
        return entry.path().filename().string().starts_with("nvidia");
    });
}

bool nvidiaNode(const std::filesystem::path& path) {
    struct stat info{};
    if (::stat(path.c_str(), &info) != 0 || !S_ISCHR(info.st_mode))
        return false;
    if (major(info.st_rdev) == 195 || major(info.st_rdev) == 238)
        return true;
    std::error_code error;
    return std::filesystem::is_symlink(path, error) && !error;
}

std::vector<std::filesystem::path> nvidiaNodes(const std::filesystem::path& devRoot) {
    std::vector<std::filesystem::path> nodes;
    std::error_code error;
    std::filesystem::directory_iterator iterator{devRoot, error};
    if (error)
        return nodes;
    for (const auto& entry : iterator) {
        if (entry.path().filename().string().starts_with("nvidia") && nvidiaNode(entry.path()))
            nodes.push_back(entry.path());
    }
    return nodes;
}

void removeCaps(const std::filesystem::path& directory) {
    std::error_code error;
    if (!std::filesystem::is_directory(directory, error))
        return;
    std::vector<std::filesystem::path> entries;
    for (std::filesystem::directory_iterator iterator{directory, error};
         !error && iterator != std::filesystem::directory_iterator{};
         ++iterator)
        entries.push_back(iterator->path());
    if (error) {
        logWarn("cannot read stale node directory {}", directory.string());
        return;
    }
    bool failed = false;
    for (const auto& entry : entries) {
        std::error_code removeError;
        std::filesystem::remove(entry, removeError);
        if (removeError) {
            logWarn("cannot remove stale node {}", entry.string());
            failed = true;
        }
    }
    if (failed)
        return;
    std::error_code emptyError;
    if (std::filesystem::is_empty(directory, emptyError) && !emptyError) {
        std::error_code removeError;
        std::filesystem::remove(directory, removeError);
        if (removeError)
            logWarn("cannot remove stale node {}", directory.string());
    }
}

std::optional<std::string> boundDriver(const std::filesystem::path& function) {
    std::error_code error;
    const auto target = std::filesystem::read_symlink(function / "driver", error);
    if (error)
        return std::nullopt;
    auto name = target.filename().string();
    if (name.empty())
        return std::nullopt;
    return name;
}

bool anyDriverBound(const GpuDevice& device) {
    return std::ranges::any_of(
        device.functions, [](const auto& function) { return boundDriver(function).has_value(); });
}

bool powerStateIs(const GpuDevice& device, std::string_view state) {
    const auto text = readSysfs(device.pciPath, "power_state");
    return text.has_value() && *text == state;
}

bool deviceGone(const GpuDevice& device) {
    std::error_code error;
    return !std::filesystem::exists(device.pciPath, error);
}

std::optional<std::filesystem::path> parentBridge(const GpuDevice& device) {
    auto parent = device.pciPath.parent_path();
    const auto name = parent.filename().string();
    if (!name.contains(':') || !name.contains('.'))
        return std::nullopt;
    return parent;
}

template <typename Predicate> bool waitFor(std::chrono::milliseconds timeout, Predicate ready) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        if (ready())
            return true;
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::sleep_for(POWER_POLL);
    }
}

}

std::size_t staleNvidiaNodes(const GpuPaths& paths) {
    if (nvidiaModulePresent(paths.sysfsRoot))
        return 0;
    return nvidiaNodes(paths.devRoot).size();
}

void cleanupStaleNvidiaNodes(const GpuPaths& paths) {
    if (nvidiaModulePresent(paths.sysfsRoot))
        return;
    for (const auto& node : nvidiaNodes(paths.devRoot)) {
        std::error_code error;
        std::filesystem::remove(node, error);
        if (error)
            logWarn("cannot remove stale node {}", node.string());
    }
    removeCaps(paths.devRoot / "nvidia-caps");
}

std::expected<void, Error> gpuWakeToD0(const GpuPaths& paths, const GpuDevice& device) {
    const auto control = device.pciPath / "power/control";
    if (!sysfsExists(paths.sysfsRoot, control.string()) ||
        !writeSysfs(paths.sysfsRoot, control.string(), "on"))
        return std::unexpected(Error::Io);
    if (waitFor(POWER_TIMEOUT, [&device] { return powerStateIs(device, "D0"); }))
        return {};
    std::ignore = writeSysfs(paths.sysfsRoot, control.string(), "auto");
    return std::unexpected(Error::Unsupported);
}

enum class GpuOffPreparation : std::uint8_t { Continue, Done };

std::expected<GpuOffPreparation, Error> prepareGpuOff(const GpuPaths& paths,
                                                      const GpuDevice& device) {
    if (device.power != GpuPowerState::D3cold)
        return GpuOffPreparation::Continue;
    if (gpuStateOf(paths) == GpuState::Unloaded) {
        cleanupStaleNvidiaNodes(paths);
        return GpuOffPreparation::Done;
    }
    if (const auto woken = gpuWakeToD0(paths, device); !woken) {
        std::println(stderr,
                     "the dGPU is powered off and the driver did not resume; reboot required");
        return std::unexpected(woken.error());
    }
    return GpuOffPreparation::Continue;
}

std::expected<void, Error> ensureGpuIdle(const GpuPaths& paths) {
    const auto busy = gpuBusyPids(paths);
    if (!busy)
        return std::unexpected(busy.error());
    if (!busy->empty()) {
        std::println(stderr, "dGPU busy, pids: {}", pidListText(*busy));
        return std::unexpected(Error::Busy);
    }
    return {};
}

std::expected<void, Error> unloadGpuModules(const GpuPaths& paths) {
    std::vector<std::string> failures;
    for (const auto& name : unloadOrder()) {
        if (auto failure = removeModule(paths, name))
            failures.push_back(*failure);
    }
    if (failures.empty())
        return {};
    for (const auto& failure : failures)
        std::println(stderr, "cannot unload {}", failure);
    std::println(stderr,
                 "hint: check `laptop-powerctl gpu status` for holders; the driver is stuck "
                 "and a reboot is required");
    return std::unexpected(Error::Busy);
}

std::expected<void, Error> unbindGpuDrivers(const GpuPaths& paths, const GpuDevice& device) {
    for (const auto& function : device.functions) {
        const auto driver = boundDriver(function);
        if (!driver)
            continue;
        const auto relative = std::filesystem::path{"bus/pci/drivers"} / *driver / "unbind";
        const auto name = function.filename().string();
        if (!writeSysfs(paths.sysfsRoot, relative.string(), name)) {
            std::println(stderr, "cannot unbind {} from {}", name, *driver);
            return std::unexpected(Error::Io);
        }
    }
    if (nvidiaModulePresent(paths.sysfsRoot) || anyDriverBound(device)) {
        std::println(stderr, "devices are still bound before the acpi call");
        return std::unexpected(Error::Busy);
    }
    return {};
}

std::expected<void, Error> acpiGpuOff(const GpuPaths& paths, const GpuDevice& device) {
    if (const auto saved = gpuOffRecordSave(paths, device); !saved) {
        std::println(stderr, "cannot save the gpu off record: {}", describe(saved.error()));
        return std::unexpected(saved.error());
    }
    const auto called = acpiCall(paths, device.acpiPath, "._OFF");
    if (!called) {
        if (const auto cleared = gpuOffRecordClear(paths); !cleared)
            logWarn("cannot clear the gpu off record: {}", describe(cleared.error()));
        return called;
    }
    if (!waitFor(POWER_TIMEOUT,
                 [&device] { return powerStateIs(device, "D3cold") || deviceGone(device); })) {
        if (const auto cleared = gpuOffRecordClear(paths); !cleared)
            logWarn("cannot clear the gpu off record: {}", describe(cleared.error()));
        std::println(stderr, "firmware accepted _OFF but the device stayed powered");
        return std::unexpected(Error::Unsupported);
    }
    return {};
}

std::expected<void, Error> helperGpuOff(const GpuPaths& paths) {
    const auto detected = gpuDetect(paths);
    if (!detected)
        return std::unexpected(detected.error());
    const GpuDevice& device = *detected;
    if (device.vendor == GpuVendor::Amd)
        return std::unexpected(Error::Unsupported);
    const auto preparation = prepareGpuOff(paths, device);
    if (!preparation)
        return std::unexpected(preparation.error());
    if (*preparation == GpuOffPreparation::Done)
        return {};
    if (!acpiPathValid(device.acpiPath))
        return std::unexpected(Error::Unsupported);
    if (const auto ensured = acpiCallEnsure(paths); !ensured)
        return ensured;
    if (const auto idle = ensureGpuIdle(paths); !idle)
        return idle;
    if (const auto unloaded = unloadGpuModules(paths); !unloaded)
        return unloaded;
    if (const auto unbound = unbindGpuDrivers(paths, device); !unbound)
        return unbound;
    const auto recheck = gpuBusyPids(paths);
    if (!recheck)
        return std::unexpected(Error::Busy);
    if (!recheck->empty()) {
        std::println(stderr, "dGPU busy, pids: {}", pidListText(*recheck));
        return std::unexpected(Error::Busy);
    }
    if (const auto off = acpiGpuOff(paths, device); !off)
        return off;
    cleanupStaleNvidiaNodes(paths);
    return {};
}
std::expected<void, Error> helperGpuOffClear(const GpuPaths& paths) {
    return gpuOffRecordClear(paths);
}

std::expected<void, Error> acpiGpuOn(const GpuPaths& paths, const GpuDevice& device) {
    if (!acpiPathValid(device.acpiPath))
        return std::unexpected(Error::Unsupported);
    if (const auto ensured = acpiCallEnsure(paths); !ensured)
        return ensured;

    std::filesystem::path bridgeControl;
    if (const auto bridge = parentBridge(device))
        bridgeControl = *bridge / "power/control";
    if (!bridgeControl.empty() && !writeSysfs(paths.sysfsRoot, bridgeControl.string(), "on"))
        return std::unexpected(Error::Io);
    struct Restore {
        const std::filesystem::path& root;
        std::filesystem::path control;

        ~Restore() {
            if (!control.empty())
                std::ignore = writeSysfs(root, control.string(), "auto");
        }
    } restore{.root = paths.sysfsRoot, .control = bridgeControl};

    if (!bridgeControl.empty()) {
        const auto realPath =
            bridgeControl.parent_path().parent_path() / "firmware_node/real_power_state";
        if (!waitFor(BRIDGE_TIMEOUT, [&] {
                const auto text = readSysfs(paths.sysfsRoot, realPath.string());
                return text.has_value() && *text == "D0";
            })) {
            std::println(stderr, "the parent bridge did not reach D0");
            return std::unexpected(Error::Unsupported);
        }
    }

    const auto called = acpiCall(paths, device.acpiPath, "._ON");
    if (!called)
        return called;
    return {};
}

std::expected<void, Error> rescanAndLoadGpu(const GpuPaths& paths, const GpuDevice& device) {
    if (const auto rescanned = writeSysfs(paths.sysfsRoot, "bus/pci/rescan", "1");
        !rescanned && rescanned.error() != Error::NotFound) {
        return std::unexpected(rescanned.error());
    }
    for (const auto& function : device.functions) {
        std::ignore =
            writeSysfs(paths.sysfsRoot, "bus/pci/drivers_probe", function.filename().string());
    }
    for (const auto& name : loadOrder()) {
        if (sysfsExists(paths.sysfsRoot, "module/" + name))
            continue;
        const auto result = modprobeRun({paths.modprobePath.string(), name});
        if (!result) {
            std::println(stderr, "cannot load {}", name);
            return result;
        }
    }
    if (!waitFor(POWER_TIMEOUT, [&device] {
            return boundDriver(device.pciPath).has_value() && powerStateIs(device, "D0");
        })) {
        std::println(stderr, "the device did not return to D0 with a driver bound");
        return std::unexpected(Error::Io);
    }
    return {};
}

std::expected<void, Error> helperGpuOn(const GpuPaths& paths) {
    const auto detected = gpuDetect(paths);
    if (!detected)
        return std::unexpected(detected.error());
    const GpuDevice& device = *detected;
    if (device.vendor == GpuVendor::Amd)
        return std::unexpected(Error::Unsupported);
    if (device.power == GpuPowerState::D3cold) {
        if (const auto powered = acpiGpuOn(paths, device); !powered)
            return powered;
    }
    if (const auto loaded = rescanAndLoadGpu(paths, device); !loaded)
        return loaded;
    if (const auto cleared = gpuOffRecordClear(paths); !cleared)
        logWarn("cannot clear the gpu off record: {}", describe(cleared.error()));
    return {};
}
std::expected<void, Error> helperGpuUnload(const GpuPaths& paths) {
    const auto detected = gpuDetect(paths);
    if (!detected)
        return std::unexpected(detected.error());
    if (detected->vendor == GpuVendor::None)
        return std::unexpected(Error::Unsupported);
    if (detected->vendor == GpuVendor::Amd)
        return {};
    if (detected->vendor == GpuVendor::Nvidia && gpuStateOf(paths) == GpuState::Unloaded) {
        cleanupStaleNvidiaNodes(paths);
        return {};
    }
    const auto busy = gpuBusyPids(paths);
    if (!busy)
        return std::unexpected(busy.error());
    if (!busy->empty()) {
        std::println(stderr, "dGPU busy, pids: {}", pidListText(*busy));
        return std::unexpected(Error::Busy);
    }
    std::vector<std::string> failures;
    for (const auto& name : unloadOrder()) {
        if (auto failure = removeModule(paths, name))
            failures.push_back(*failure);
    }
    if (!failures.empty()) {
        for (const auto& failure : failures)
            std::println(stderr, "cannot unload {}", failure);
        std::println(stderr,
                     "hint: check `laptop-powerctl gpu status` for holders; the driver is stuck "
                     "and a reboot is required");
        return std::unexpected(Error::Busy);
    }
    cleanupStaleNvidiaNodes(paths);
    return {};
}

std::expected<void, Error> helperGpuLoad(const GpuPaths& paths) {
    const auto detected = gpuDetect(paths);
    if (!detected)
        return std::unexpected(detected.error());
    if (detected->vendor == GpuVendor::None)
        return std::unexpected(Error::Unsupported);
    if (detected->vendor == GpuVendor::Amd)
        return {};
    for (const auto& name : loadOrder()) {
        if (sysfsExists(paths.sysfsRoot, "module/" + name))
            continue;
        const auto result = modprobeRun({paths.modprobePath.string(), name});
        if (!result) {
            std::println(stderr, "cannot load {}", name);
            return result;
        }
    }
    return {};
}

namespace {

std::optional<std::int64_t> readInt64Attribute(const std::filesystem::path& directory,
                                               std::string_view name) {
    const auto text = readSysfs(directory, name);
    if (!text)
        return std::nullopt;
    std::int64_t value{};
    const auto [pointer, error] = std::from_chars(text->data(), text->data() + text->size(), value);
    if (error != std::errc{} || pointer != text->data() + text->size())
        return std::nullopt;
    return value;
}

std::vector<std::filesystem::path> packageDirectories(const GpuPaths& paths) {
    std::error_code error;
    const std::filesystem::directory_iterator iterator{paths.sysfsRoot / "class/powercap", error};
    if (error)
        return {};
    std::vector<std::filesystem::path> packages;
    for (const auto& entry : iterator) {
        const std::string name = entry.path().filename().string();
        if (!name.starts_with("intel-rapl:"))
            continue;
        const auto label = readSysfs(entry.path(), "name");
        if (label) {
            if (label->starts_with("package"))
                packages.push_back(entry.path());
        } else if (name == "intel-rapl:0") {
            packages.push_back(entry.path());
        }
    }
    return packages;
}

struct PackageSample {
    std::int64_t energy{0};
    std::int64_t maximum{0};
};

}

std::expected<double, Error> helperCpuPower(const GpuPaths& paths) {
    const auto packages = packageDirectories(paths);
    if (packages.empty())
        return std::unexpected(Error::Unsupported);
    std::vector<PackageSample> first;
    first.reserve(packages.size());
    for (const auto& package : packages) {
        const auto energy = readInt64Attribute(package, "energy_uj");
        const auto maximum = readInt64Attribute(package, "max_energy_range_uj");
        if (!energy || !maximum)
            return std::unexpected(Error::Unsupported);
        first.push_back(PackageSample{.energy = *energy, .maximum = *maximum});
    }
    const auto start = std::chrono::steady_clock::now();
    std::this_thread::sleep_for(std::chrono::milliseconds{100});
    const auto elapsed = std::chrono::steady_clock::now() - start;
    std::int64_t total{0};
    for (std::size_t index = 0; index < packages.size(); ++index) {
        const auto energy = readInt64Attribute(packages[index], "energy_uj");
        if (!energy)
            return std::unexpected(Error::Unsupported);
        std::int64_t delta = *energy - first[index].energy;
        if (delta < 0)
            delta += first[index].maximum;
        total += delta;
    }
    const double seconds = std::chrono::duration<double>{elapsed}.count();
    if (seconds <= 0.0)
        return std::unexpected(Error::Unsupported);
    return static_cast<double>(total) / 1'000'000.0 / seconds;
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

std::expected<void, Error> helperUsbAutosuspend(const GpuPaths& paths, bool autosuspend) {
    const std::string value = autosuspend ? "auto" : "on";
    bool failures{false};
    std::error_code error;
    std::filesystem::directory_iterator iterator{paths.sysfsRoot / "bus/usb/devices", error};
    if (error) {
        if (error == std::errc::no_such_file_or_directory)
            return {};
        return std::unexpected(Error::Io);
    }
    const std::filesystem::directory_iterator end{};
    for (; iterator != end; iterator.increment(error)) {
        const auto relative = std::filesystem::path{"bus/usb/devices"} /
                              iterator->path().filename() / "power/control";
        if (!sysfsExists(paths.sysfsRoot, relative.string()))
            continue;
        if (!writeSysfs(paths.sysfsRoot, relative.string(), value)) {
            std::println(stderr, "cannot write {}", relative.string());
            failures = true;
        }
    }
    if (error)
        return std::unexpected(Error::Io);
    std::error_code directoryError;
    std::filesystem::create_directories(paths.runDir, directoryError);
    if (directoryError || !writeSysfs(paths.runDir, "usb-autosuspend", value))
        return std::unexpected(Error::Io);
    return failures ? std::unexpected(Error::Io) : std::expected<void, Error>{};
}

std::expected<void, Error> helperUsbAutosuspendClear(const GpuPaths& paths) {
    std::error_code error;
    std::filesystem::remove(paths.runDir / "usb-autosuspend", error);
    if (error)
        return std::unexpected(Error::Io);
    return {};
}

std::expected<void, Error> helperUsbAutosuspendDevice(const GpuPaths& paths,
                                                      std::string_view name) {
    if (!sysfsNameValid(name, "._:-"))
        return std::unexpected(Error::Invalid);
    const auto state = readSysfs(paths.runDir, "usb-autosuspend");
    if (!state || (*state != "auto" && *state != "on"))
        return {};
    const auto relative =
        std::filesystem::path{"bus/usb/devices"} / std::string{name} / "power/control";
    if (!sysfsExists(paths.sysfsRoot, relative.string()))
        return {};
    return writeSysfs(paths.sysfsRoot, relative.string(), *state);
}

}
