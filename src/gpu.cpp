#include "powerctl/gpu.hpp"

#include <cerrno>
#include <charconv>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <format>
#include <print>
#include <string>
#include <unistd.h>
#include <vector>

#include "powerctl/exec.hpp"
#include "powerctl/log.hpp"
#include "powerctl/sysfs.hpp"

namespace powerctl {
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
    if (text.empty())
        return false;
    for (const char symbol : text) {
        if (symbol < '0' || symbol > '9')
            return false;
    }
    return true;
}

bool holdsNvidiaFd(const std::filesystem::path& procRoot, std::string_view pid) {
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
        if (target.string().starts_with(NVIDIA_FD_PREFIX))
            return true;
    }
    return false;
}

std::expected<void, Error> callHelper(const GpuPaths& paths, std::string_view operation,
                                      bool dryRun) {
    const std::vector<std::string> args{paths.helperPath.string(), std::string{operation}};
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

std::vector<std::string> loadOrder() { return {"nvidia_drm", "nvidia_uvm"}; }

GpuPaths gpuPathsDefault() {
    GpuPaths paths;
    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    const std::filesystem::path base =
        runtime != nullptr && *runtime != '\0' ? std::filesystem::path{runtime}
                                               : std::filesystem::temp_directory_path();
    paths.pinPath = base / "powerctl-gpu.pin";
    return paths;
}

GpuState gpuStateOf(const GpuPaths& paths) {
    if (sysfsExists(paths.sysfsRoot, "module/nvidia_drm") ||
        sysfsExists(paths.sysfsRoot, "module/nvidia"))
        return GpuState::Loaded;
    if (sysfsExists(paths.sysfsRoot, "module"))
        return GpuState::Unloaded;
    return GpuState::Unknown;
}

std::string_view gpuStateName(GpuState state) {
    switch (state) {
        case GpuState::Loaded:
            return "loaded";
        case GpuState::Unloaded:
            return "unloaded";
        case GpuState::Unknown:
            return "unknown";
    }
    return "unknown";
}

std::vector<pid_t> gpuBusyPids(const GpuPaths& paths) {
    std::vector<pid_t> busy;
    std::error_code error;
    std::filesystem::directory_iterator iterator{paths.procRoot, error};
    if (error)
        return busy;
    for (const auto& entry : iterator) {
        const auto name = entry.path().filename().string();
        if (!isNumeric(name))
            continue;
        int value{};
        const auto [pointer, parseError] = std::from_chars(name.data(), name.data() + name.size(), value);
        if (parseError != std::errc{} || pointer != name.data() + name.size())
            continue;
        if (holdsNvidiaFd(paths.procRoot, name))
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
    if (!file)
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
        logWarn("dGPU is busy, pids: {}", pids);
        return std::unexpected(Error::Busy);
    }
    return callHelper(paths, "gpu-off", dryRun);
}

std::expected<void, Error> gpuLoad(const GpuPaths& paths, bool dryRun) {
    if (gpuStateOf(paths) == GpuState::Loaded)
        return {};
    return callHelper(paths, "gpu-on", dryRun);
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
    const auto status = runCommandStatus(command, std::chrono::milliseconds{-1});
    [[maybe_unused]] const auto cleared = gpuPinWrite(paths, false);
    if (const auto unloaded = gpuUnload(paths, false); !unloaded)
        logWarn("dGPU left loaded: {}", describe(unloaded.error()));
    if (!status)
        return std::unexpected(status.error());
    return *status;
}

}
