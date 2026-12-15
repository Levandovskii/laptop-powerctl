#pragma once

#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "laptop-powerctl/config.hpp"
#include "laptop-powerctl/error.hpp"
#include "laptop-powerctl/gpu.hpp"
#include "laptop-powerctl/power.hpp"

namespace laptop_powerctl {

struct PmKnob {
    std::string_view key;
    std::string_view sysfsPath;
};

std::span<const PmKnob> pmKnobs();
std::optional<std::string>
pmValueFor(std::string_view key, const Config& config, PowerSource source);
bool pmValueAllowed(std::string_view key, std::string_view value);
bool pmKnobAvailable(const std::filesystem::path& sysfsRoot, std::string_view key);
std::expected<void, Error> pmApply(const Config& config,
                                   const std::filesystem::path& sysfsRoot,
                                   PowerSource source,
                                   bool dryRun);

std::expected<void, Error> helperProfileSet(std::string_view name);
std::expected<void, Error> helperPpdAction(std::string_view name, bool enable);
std::expected<void, Error> helperGpuRuntimePm(const GpuPaths& paths, bool automatic);
std::expected<void, Error> gpuWakeToD0(const GpuPaths& paths, const GpuDevice& device);

void sanitizeEnvironment();
bool callerAllowed();
std::expected<int, Error>
helperLockAcquire(const std::filesystem::path& runDir,
                  std::chrono::milliseconds timeout = std::chrono::milliseconds{10000});
std::expected<void, Error> helperGpuOff(const GpuPaths& paths);
std::expected<void, Error> helperGpuOn(const GpuPaths& paths);
std::expected<void, Error> helperGpuOffClear(const GpuPaths& paths);
std::expected<void, Error> helperGpuUnload(const GpuPaths& paths);
std::expected<void, Error> helperGpuLoad(const GpuPaths& paths);
std::expected<double, Error> helperCpuPower(const GpuPaths& paths);
std::size_t staleNvidiaNodes(const GpuPaths& paths);
void cleanupStaleNvidiaNodes(const GpuPaths& paths);
std::expected<void, Error>
helperPmSet(const std::filesystem::path& sysfsRoot, std::string_view key, std::string_view value);
std::expected<void, Error> helperUsbAutosuspend(const GpuPaths& paths, bool autosuspend);
std::expected<void, Error> helperUsbAutosuspendClear(const GpuPaths& paths);
std::expected<void, Error> helperUsbAutosuspendDevice(const GpuPaths& paths, std::string_view name);

}
