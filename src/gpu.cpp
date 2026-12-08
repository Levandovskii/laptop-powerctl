#include "laptop-powerctl/gpu.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "laptop-powerctl/exec.hpp"
#include "laptop-powerctl/log.hpp"
#include "laptop-powerctl/sysfs.hpp"

namespace laptop_powerctl {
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
            if (prefix.starts_with(NVIDIA_FD_PREFIX) ? text.starts_with(prefix) : text == prefix)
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
    const int status = runCommandInherit(args, HELPER_TIMEOUT);
    if (status == 0)
        return {};
    if (status == 3)
        return std::unexpected(Error::Busy);
    if (status == 2)
        return std::unexpected(Error::Invalid);
    return std::unexpected(Error::Spawn);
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
        sysfsExists(paths.sysfsRoot, "module/nvidia_drm")) {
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
    std::filesystem::path base;
    if (runtime != nullptr && *runtime != '\0') {
        base = std::filesystem::path{runtime};
    } else {
        const char* home = std::getenv("HOME");
        if (home != nullptr && *home != '\0') {
            base = std::filesystem::path{home} / ".cache" / "laptop-powerctl";
        } else {
            std::error_code tempError;
            auto temp = std::filesystem::temp_directory_path(tempError);
            if (tempError)
                temp = std::filesystem::path{"/tmp"};
            base = temp / ("laptop-powerctl-" + std::to_string(getuid()));
        }
    }
    paths.pinPath = base / "laptop-powerctl-gpu.pin";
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

namespace {

int openPinFile(const std::filesystem::path& path, int flags) {
    const int openFlags =
        static_cast<int>(static_cast<unsigned>(flags) | static_cast<unsigned>(O_NOFOLLOW) |
                         static_cast<unsigned>(O_CLOEXEC));
    return ::open(path.c_str(), openFlags, 0600);
}

std::string readPin(int descriptor) {
    std::string text;
    std::array<char, 128> buffer{};
    const ssize_t length = pread(descriptor, buffer.data(), buffer.size(), 0);
    if (length <= 0)
        return text;
    text.assign(buffer.data(), static_cast<std::size_t>(length));
    while (!text.empty() && std::string_view{" \t\r\n"}.contains(text.back()))
        text.pop_back();
    return text;
}

std::optional<pid_t> livePinPid(std::string_view text) {
    if (text.empty())
        return std::nullopt;
    int value{};
    const auto [pointer, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || pointer != text.data() + text.size() || value <= 0)
        return std::nullopt;
    errno = 0;
    if (kill(static_cast<pid_t>(value), 0) == 0 || errno == EPERM)
        return static_cast<pid_t>(value);
    return std::nullopt;
}

bool writePin(int descriptor, std::string_view content) {
    if (ftruncate(descriptor, 0) != 0)
        return false;
    std::string data{content};
    data += '\n';
    std::size_t offset{0};
    while (offset < data.size()) {
        const ssize_t written = pwrite(
            descriptor, data.data() + offset, data.size() - offset, static_cast<off_t>(offset));
        if (written < 0) {
            if (errno == EINTR)
                continue;
            return false;
        }
        offset += static_cast<std::size_t>(written);
    }
    return true;
}

void closePin(int descriptor, const std::filesystem::path& path, std::string_view expected) {
    if (readPin(descriptor) == expected) {
        std::error_code error;
        std::filesystem::remove(path, error);
    }
    close(descriptor);
}

bool ensurePinDirectory(const std::filesystem::path& path) {
    const auto parent = path.parent_path();
    if (parent.empty())
        return true;
    std::error_code error;
    if (!std::filesystem::exists(parent, error)) {
        std::filesystem::create_directories(parent.parent_path(), error);
        if (error)
            return false;
        if (::mkdir(parent.c_str(), 0700) != 0 && errno != EEXIST)
            return false;
    }
    const int descriptor = ::open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (descriptor < 0)
        return false;
    struct stat info{};
    if (::fstat(descriptor, &info) != 0 || !S_ISDIR(info.st_mode) || info.st_uid != getuid()) {
        ::close(descriptor);
        return false;
    }
    if ((info.st_mode & static_cast<mode_t>(0777)) != 0700 && ::fchmod(descriptor, 0700) != 0) {
        ::close(descriptor);
        return false;
    }
    ::close(descriptor);
    return true;
}

}

bool gpuPinned(const GpuPaths& paths) {
    const int descriptor = openPinFile(paths.pinPath, O_RDONLY);
    if (descriptor < 0)
        return false;
    if (flock(descriptor, LOCK_SH | LOCK_NB) != 0) {
        close(descriptor);
        return true;
    }
    const auto content = readPin(descriptor);
    if (content == "manual" || livePinPid(content)) {
        close(descriptor);
        return true;
    }
    std::error_code error;
    std::filesystem::remove(paths.pinPath, error);
    close(descriptor);
    return false;
}

std::expected<void, Error> gpuPinWrite(const GpuPaths& paths, bool pinned) {
    if (!ensurePinDirectory(paths.pinPath))
        return std::unexpected(Error::Io);
    const int descriptor = openPinFile(paths.pinPath, pinned ? (O_RDWR | O_CREAT) : O_RDWR);
    if (descriptor < 0) {
        if (!pinned && errno == ENOENT)
            return {};
        return std::unexpected(Error::Io);
    }
    if (flock(descriptor, LOCK_EX | LOCK_NB) != 0) {
        close(descriptor);
        return std::unexpected(Error::Busy);
    }
    const auto content = readPin(descriptor);
    if (livePinPid(content)) {
        close(descriptor);
        return std::unexpected(Error::Busy);
    }
    if (!pinned) {
        std::error_code error;
        std::filesystem::remove(paths.pinPath, error);
        close(descriptor);
        return {};
    }
    if (content == "manual") {
        close(descriptor);
        return {};
    }
    const bool written = writePin(descriptor, "manual");
    close(descriptor);
    return written ? std::expected<void, Error>{} : std::unexpected(Error::Io);
}

namespace {

std::expected<void, Error> gpuUnloadImpl(const GpuPaths& paths, bool dryRun, bool ignorePin) {
    if (!ignorePin && gpuPinned(paths)) {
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

}

std::expected<void, Error> gpuUnload(const GpuPaths& paths, bool dryRun) {
    return gpuUnloadImpl(paths, dryRun, false);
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
    const std::string owner = std::to_string(getpid());
    if (!ensurePinDirectory(paths.pinPath)) {
        logError("cannot create the gpu pin directory");
        return std::unexpected(Error::Io);
    }
    const int descriptor = openPinFile(paths.pinPath, O_RDWR | O_CREAT);
    if (descriptor < 0) {
        logError("cannot open the gpu pin file");
        return std::unexpected(Error::Io);
    }
    if (flock(descriptor, LOCK_EX | LOCK_NB) != 0) {
        close(descriptor);
        logError("another gpu-run session is already active");
        return std::unexpected(Error::Busy);
    }
    const auto content = readPin(descriptor);
    if (content == "manual" || livePinPid(content)) {
        close(descriptor);
        logError("another gpu-run session is already active");
        return std::unexpected(Error::Busy);
    }
    if (!writePin(descriptor, owner)) {
        close(descriptor);
        return std::unexpected(Error::Io);
    }

    const auto loaded = gpuLoad(paths, false);
    if (!loaded) {
        closePin(descriptor, paths.pinPath, owner);
        return std::unexpected(loaded.error());
    }
    const auto status = runCommandStatus(command);
    if (const auto unloaded = gpuUnloadImpl(paths, false, true); !unloaded)
        logWarn("dGPU left loaded: {}", describe(unloaded.error()));
    closePin(descriptor, paths.pinPath, owner);
    if (!status)
        return std::unexpected(status.error());
    return *status;
}

}
