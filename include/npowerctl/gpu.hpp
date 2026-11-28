#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "npowerctl/error.hpp"
#include "npowerctl/paths.hpp"

namespace npowerctl {

enum class GpuState : std::uint8_t { Loaded, Unloaded, Unknown };

struct GpuPaths {
    std::filesystem::path sysfsRoot{"/sys"};
    std::filesystem::path procRoot{"/proc"};
    std::filesystem::path pinPath;
    std::filesystem::path helperPath{helperExecutable()};
};

GpuPaths gpuPathsDefault();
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

} // namespace npowerctl
