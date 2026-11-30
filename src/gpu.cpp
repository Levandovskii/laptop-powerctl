#include "niri-powerctl/gpu.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <csignal>
#include <cstdlib>
#include <format>
#include <fstream>
#include <print>
#include <string>
#include <unistd.h>
#include <vector>

#include "niri-powerctl/exec.hpp"
#include "niri-powerctl/log.hpp"
#include "niri-powerctl/sysfs.hpp"

namespace niri_powerctl {
namespace {

constexpr std::string_view NVIDIA_FD_PREFIX{"/dev/nvidia"};
constexpr auto HELPER_TIMEOUT = std::chrono::milliseconds{30000};

std::string join(const std::vector<std::string>& args) {
    std::string line;
    for (const auto& argument : args) {
        if (!line.empty())
            line += ' ';
        line += argument;
    }
    return line;
}

bool isNumeric(std::string_view text) {
    return !text.empty() &&
           std::ranges::all_of(text, [](char symbol) { return symbol >= '0' && symbol <= '9'; });
}

bool holdsGpuFd(const std::filesystem::path& procRoot,
                std::string_view pid,
                const std::vector<std::string>& prefixes) {
    std::error_code error;
    const auto fdDirectory = procRoot / pid / "fd";
    std::filesystem::directory_iterator iterator{fdDirectory, error};
    if (error)
        return false;
    for (const auto& entry : iterator) {
        std::error_code linkError;
        const auto target = std::filesystem::read_symlink(entry.path(), linkError);
        if (linkError)
            continue;
        const auto text = target.string();
        for (const auto& prefix : prefixes) {
            if (text.starts_with(prefix))
                return true;
        }
    }
    return false;
}

GpuVendor vendorFromId(std::string_view identifier) {
    if (identifier == "0x10de")
        return GpuVendor::Nvidia;
    if (identifier == "0x1002")
        return GpuVendor::Amd;
    return GpuVendor::None;
}

bool nvidiaRuntimeD3(const GpuPaths& paths, const std::filesystem::path& pciPath) {
    if (pciPath.empty())
        return false;
    const auto relative =
        std::filesystem::path{"driver/nvidia/gpus"} / pciPath.filename() / "power";
    const auto text = readSysfs(paths.procRoot, relative.string());
    if (!text)
        return false;
    const auto line = text->find("Runtime D3 status:");
    if (line == std::string::npos)
        return false;
    const auto rest = std::string_view{*text}.substr(line);
    return rest.contains("Enabled") && !rest.contains("Not supported");
}

std::vector<std::string> gpuFdPrefixes(const GpuDevice& device) {
    std::vector<std::string> prefixes;
    if (!device.renderNode.empty())
        prefixes.push_back(device.renderNode);
    if (!device.cardNode.empty())
        prefixes.push_back(device.cardNode);
    prefixes.emplace_back(NVIDIA_FD_PREFIX);
    return prefixes;
}

std::expected<void, Error>
callHelper(const GpuPaths& paths, std::span<const std::string> operations, bool dryRun) {
    std::vector<std::string> args;
    args.reserve(operations.size() + 1);
    args.push_back(paths.helperPath.string());
    args.insert(args.end(), operations.begin(), operations.end());
    if (dryRun) {
        std::println("would run: {}", join(args));
        return {};
    }
    if (runCommandInherit(args, HELPER_TIMEOUT) != 0)
        return std::unexpected(Error::Spawn);
    return {};
}

}

std::vector<std::string> unloadOrder() {
    return {"nvidia_drm", "nvidia_uvm", "nvidia_modeset", "nvidia"};
}

std::vector<std::string> loadOrder() {
    return {"nvidia_drm", "nvidia_uvm"};
}

GpuDevice fallbackDevice(const GpuPaths& paths) {
    GpuDevice device;
    if (sysfsExists(paths.sysfsRoot, "module/nvidia") ||
        sysfsExists(paths.sysfsRoot, "module/nvidia_drm") ||
        sysfsExists(paths.sysfsRoot, "module")) {
        device.vendor = GpuVendor::Nvidia;
        device.mode = GpuPowerMode::ModuleUnload;
    }
    return device;
}

bool isDiscreteCandidate(const std::filesystem::path& device, GpuVendor& vendor) {
    const auto vendorText = readSysfs(device, "vendor");
    if (!vendorText)
        return false;
    vendor = vendorFromId(*vendorText);
    if (vendor == GpuVendor::None)
        return false;
    const auto classText = readSysfs(device, "class");
    if (!classText || !classText->starts_with("0x03"))
        return false;
    const auto bootText = readSysfs(device, "boot_vga");
    return !(bootText && *bootText == "1");
}

std::filesystem::path canonicalDevicePath(const std::filesystem::path& device) {
    std::error_code error;
    const auto canonical = std::filesystem::weakly_canonical(device, error);
    return error ? device : canonical;
}

GpuDevice detectPciDevice(const GpuPaths& paths) {
    GpuDevice device;
    const auto devices = paths.sysfsRoot / "bus/pci/devices";
    std::error_code error;
    std::filesystem::directory_iterator iterator{devices, error};
    if (error)
        return device;
    for (const auto& entry : iterator) {
        GpuVendor vendor{GpuVendor::None};
        if (!isDiscreteCandidate(entry.path(), vendor))
            continue;
        device.vendor = vendor;
        device.pciPath = canonicalDevicePath(entry.path());
        break;
    }
    if (!device.pciPath.empty()) {
        const auto status = readSysfs(device.pciPath, "power/runtime_status");
        if (status)
            device.runtimeStatus = *status;
    }
    return device;
}

void findDrmNodes(const GpuPaths& paths, GpuDevice& device) {
    std::error_code error;
    const auto drm = paths.sysfsRoot / "class/drm";
    std::filesystem::directory_iterator iterator{drm, error};
    if (error)
        return;
    for (const auto& entry : iterator) {
        const auto name = entry.path().filename().string();
        const auto link = entry.path() / "device";
        std::error_code linkError;
        const auto target = std::filesystem::weakly_canonical(link, linkError);
        if (linkError || target != device.pciPath)
            continue;
        if (name.starts_with("renderD") && device.renderNode.empty())
            device.renderNode = "/dev/dri/" + name;
        if (name.starts_with("card") && device.cardNode.empty())
            device.cardNode = "/dev/dri/" + name;
    }
}

void resolvePowerMode(const GpuPaths& paths, GpuDevice& device) {
    if (device.vendor == GpuVendor::Nvidia) {
        device.runtimeD3 = nvidiaRuntimeD3(paths, device.pciPath);
        device.mode = device.runtimeD3 ? GpuPowerMode::RuntimePm : GpuPowerMode::ModuleUnload;
        return;
    }
    device.mode = GpuPowerMode::RuntimePm;
}

GpuDevice gpuDetect(const GpuPaths& paths) {
    GpuDevice device = detectPciDevice(paths);
    if (device.vendor == GpuVendor::None)
        return fallbackDevice(paths);
    findDrmNodes(paths, device);
    resolvePowerMode(paths, device);
    return device;
}

std::string_view gpuVendorName(GpuVendor vendor) {
    if (vendor == GpuVendor::Nvidia)
        return "nvidia";
    if (vendor == GpuVendor::Amd)
        return "amd";
    return "none";
}

std::string_view gpuModeName(GpuPowerMode mode) {
    if (mode == GpuPowerMode::ModuleUnload)
        return "module-unload";
    if (mode == GpuPowerMode::RuntimePm)
        return "runtime-pm";
    return "none";
}

std::vector<std::string> gpuDrmNodes(const GpuDevice& device) {
    std::vector<std::string> nodes;
    if (!device.cardNode.empty())
        nodes.push_back(device.cardNode);
    if (!device.renderNode.empty())
        nodes.push_back(device.renderNode);
    return nodes;
}

GpuPaths gpuPathsDefault() {
    GpuPaths paths;
    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    const std::filesystem::path base = runtime != nullptr && *runtime != '\0'
                                           ? std::filesystem::path{runtime}
                                           : std::filesystem::temp_directory_path();
    paths.pinPath = base / "niri-powerctl-gpu.pin";
    return paths;
}

GpuState gpuStateOf(const GpuPaths& paths) {
    if (sysfsExists(paths.sysfsRoot, "module/nvidia_drm"))
        return GpuState::Loaded;
    if (sysfsExists(paths.sysfsRoot, "module/nvidia") ||
        sysfsExists(paths.sysfsRoot, "module/nvidia_modeset") ||
        sysfsExists(paths.sysfsRoot, "module/nvidia_uvm"))
        return GpuState::Partial;
    if (sysfsExists(paths.sysfsRoot, "module"))
        return GpuState::Unloaded;
    return GpuState::Unknown;
}

std::string_view gpuStateName(GpuState state) {
    switch (state) {
    case GpuState::Loaded:
        return "loaded";
    case GpuState::Partial:
        return "partial";
    case GpuState::Unloaded:
        return "unloaded";
    case GpuState::Unknown:
        return "unknown";
    }
    return "unknown";
}

std::vector<pid_t> gpuBusyPids(const GpuPaths& paths) {
    std::vector<pid_t> busy;
    const auto prefixes = gpuFdPrefixes(gpuDetect(paths));
    std::error_code error;
    std::filesystem::directory_iterator iterator{paths.procRoot, error};
    if (error)
        return busy;
    for (const auto& entry : iterator) {
        const auto name = entry.path().filename().string();
        if (!isNumeric(name))
            continue;
        int value{};
        const auto [pointer, parseError] =
            std::from_chars(name.data(), name.data() + name.size(), value);
        if (parseError != std::errc{} || pointer != name.data() + name.size())
            continue;
        if (holdsGpuFd(paths.procRoot, name, prefixes))
            busy.push_back(static_cast<pid_t>(value));
    }
    return busy;
}

bool gpuPinned(const GpuPaths& paths) {
    std::error_code error;
    std::ifstream file{paths.pinPath};
    if (!file)
        return false;
    int pid{0};
    std::string token;
    if (!(file >> token)) {
        std::filesystem::remove(paths.pinPath, error);
        return false;
    }
    if (token == "manual")
        return true;
    int value{};
    const auto [pointer, parseError] =
        std::from_chars(token.data(), token.data() + token.size(), value);
    if (parseError != std::errc{} || pointer != token.data() + token.size() || value <= 0) {
        std::filesystem::remove(paths.pinPath, error);
        return false;
    }
    pid = value;
    if (kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM)
        return true;
    std::filesystem::remove(paths.pinPath, error);
    return false;
}

static std::expected<void, Error> writePinFile(const GpuPaths& paths, std::string_view content) {
    std::error_code error;
    std::ofstream file{paths.pinPath, std::ios::trunc};
    if (!file.is_open())
        return std::unexpected(Error::Io);
    file << content << '\n';
    file.flush();
    if (!file) {
        std::filesystem::remove(paths.pinPath, error);
        return std::unexpected(Error::Io);
    }
    return {};
}

std::expected<void, Error> gpuPinWrite(const GpuPaths& paths, bool pinned) {
    std::error_code error;
    if (!pinned) {
        std::filesystem::remove(paths.pinPath, error);
        return {};
    }
    return writePinFile(paths, "manual");
}

std::expected<void, Error> gpuUnload(const GpuPaths& paths, bool dryRun) {
    if (gpuPinned(paths)) {
        logWarn("dGPU is pinned by a running gpu-run session");
        return std::unexpected(Error::Busy);
    }
    const auto device = gpuDetect(paths);
    if (device.vendor == GpuVendor::None)
        return std::unexpected(Error::Unsupported);
    if (device.vendor == GpuVendor::Nvidia && gpuStateOf(paths) == GpuState::Unloaded)
        return {};
    const auto busy = gpuBusyPids(paths);
    if (!busy.empty()) {
        std::string pids;
        for (const auto pid : busy) {
            if (!pids.empty())
                pids += ' ';
            pids += std::to_string(pid);
        }
        logWarn("dGPU is busy, pids: {}", pids);
        return std::unexpected(Error::Busy);
    }
    if (device.mode == GpuPowerMode::ModuleUnload)
        return callHelper(paths, std::array<std::string, 1>{"gpu-off"}, dryRun);
    if (device.mode == GpuPowerMode::RuntimePm)
        return callHelper(paths, std::array<std::string, 2>{"gpu-pm", "auto"}, dryRun);
    return std::unexpected(Error::Unsupported);
}

std::expected<void, Error> gpuLoad(const GpuPaths& paths, bool dryRun) {
    const auto device = gpuDetect(paths);
    if (device.vendor == GpuVendor::None)
        return std::unexpected(Error::Unsupported);
    if (device.mode == GpuPowerMode::ModuleUnload) {
        if (gpuStateOf(paths) == GpuState::Loaded)
            return {};
        return callHelper(paths, std::array<std::string, 1>{"gpu-on"}, dryRun);
    }
    if (device.mode == GpuPowerMode::RuntimePm)
        return callHelper(paths, std::array<std::string, 2>{"gpu-pm", "on"}, dryRun);
    return std::unexpected(Error::Unsupported);
}

std::expected<int, Error> gpuRun(const GpuPaths& paths, std::span<const std::string> command) {
    if (command.empty())
        return std::unexpected(Error::Usage);
    if (gpuPinned(paths)) {
        logError("another gpu-run session is already active");
        return std::unexpected(Error::Busy);
    }
    const std::string owner = std::to_string(getpid());
    if (const auto pinned = writePinFile(paths, owner); !pinned)
        return std::unexpected(pinned.error());

    const auto loaded = gpuLoad(paths, false);
    if (!loaded) {
        [[maybe_unused]] const auto cleared = gpuPinWrite(paths, false);
        return std::unexpected(loaded.error());
    }
    const auto status = runCommandStatus(command);
    [[maybe_unused]] const auto cleared = gpuPinWrite(paths, false);
    if (const auto unloaded = gpuUnload(paths, false); !unloaded)
        logWarn("dGPU left loaded: {}", describe(unloaded.error()));
    if (!status)
        return std::unexpected(status.error());
    return *status;
}

}
