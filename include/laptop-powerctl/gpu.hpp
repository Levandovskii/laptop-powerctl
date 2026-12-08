#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "laptop-powerctl/error.hpp"
#include "laptop-powerctl/paths.hpp"

namespace laptop_powerctl {

enum class GpuState : std::uint8_t { Loaded, Partial, Unloaded, Unknown };
enum class GpuVendor : std::uint8_t { None, Nvidia, Amd };
enum class GpuPowerMode : std::uint8_t { None, ModuleUnload, RuntimePm };

struct GpuDevice {
    GpuVendor vendor{GpuVendor::None};
    GpuPowerMode mode{GpuPowerMode::None};
    std::filesystem::path pciPath;
    std::string cardNode;
    std::string renderNode;
    std::string runtimeStatus;
    bool runtimeD3{false};
};

struct GpuPaths {
    std::filesystem::path sysfsRoot{"/sys"};
    std::filesystem::path procRoot{"/proc"};
    std::filesystem::path pinPath;
    std::filesystem::path helperPath{helperExecutable()};
};

GpuPaths gpuPathsDefault();
GpuDevice gpuDetect(const GpuPaths& paths);
std::string_view gpuVendorName(GpuVendor vendor);
std::string_view gpuModeName(GpuPowerMode mode);
std::vector<std::string> gpuDrmNodes(const GpuDevice& device);
GpuState gpuStateOf(const GpuPaths& paths);
std::string_view gpuStateName(GpuState state);
std::vector<pid_t> gpuBusyPids(const GpuPaths& paths);
bool gpuPinned(const GpuPaths& paths);
std::expected<void, Error> gpuPinWrite(const GpuPaths& paths, bool pinned);
std::expected<void, Error> gpuUnload(const GpuPaths& paths, bool dryRun);
std::expected<void, Error> gpuLoad(const GpuPaths& paths, bool dryRun);
std::expected<int, Error> gpuRun(const GpuPaths& paths, std::span<const std::string> command);
std::vector<std::string> unloadOrder();
std::vector<std::string> loadOrder();

}
