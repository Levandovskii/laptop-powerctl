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
enum class GpuOffMethod : std::uint8_t { Auto, RuntimePm, Acpi, None };
enum class GpuPowerState : std::uint8_t { D0, D1, D2, D3hot, D3cold, Unknown };

struct GpuDevice {
    GpuVendor vendor{GpuVendor::None};
    GpuOffMethod mode{GpuOffMethod::None};
    GpuPowerState power{GpuPowerState::Unknown};
    std::filesystem::path pciPath;
    std::vector<std::filesystem::path> functions;
    std::string cardNode;
    std::string renderNode;
    std::string runtimeStatus;
    std::string acpiPath;
    bool runtimeD3{false};
};

struct GpuPaths {
    std::filesystem::path sysfsRoot{"/sys"};
    std::filesystem::path procRoot{"/proc"};
    std::filesystem::path pinPath;
    std::filesystem::path helperPath{helperExecutable()};
};

GpuPaths gpuPathsDefault();
std::expected<GpuDevice, Error> gpuDetect(const GpuPaths& paths);
std::string_view gpuVendorName(GpuVendor vendor);
std::string_view gpuMethodName(GpuOffMethod method);
std::string_view gpuPowerStateName(GpuPowerState state);
std::vector<std::string> gpuDrmNodes(const GpuDevice& device);
GpuState gpuStateOf(const GpuPaths& paths);
std::string_view gpuStateName(GpuState state);
std::expected<std::vector<pid_t>, Error> gpuBusyPids(const GpuPaths& paths);
bool gpuPinned(const GpuPaths& paths);
std::expected<void, Error> gpuPinWrite(const GpuPaths& paths, bool pinned);
std::expected<void, Error> gpuUnload(const GpuPaths& paths, bool dryRun);
std::expected<void, Error> gpuLoad(const GpuPaths& paths, bool dryRun);
std::expected<int, Error> gpuRun(const GpuPaths& paths, std::span<const std::string> command);
std::vector<std::string> unloadOrder();
std::vector<std::string> loadOrder();

}
