#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "powerctl/config.hpp"
#include "powerctl/error.hpp"
#include "powerctl/gpu.hpp"
#include "powerctl/power.hpp"

namespace powerctl {

struct PmKnob {
    std::string_view key;
    std::string_view sysfsPath;
};

std::span<const PmKnob> pmKnobs();
std::optional<std::string> pmValueFor(std::string_view key, const Config& config,
                                      PowerSource source);
bool pmValueAllowed(std::string_view key, std::string_view value);
bool pmKnobAvailable(const std::filesystem::path& sysfsRoot, std::string_view key);
std::expected<void, Error> pmApply(const Config& config, const std::filesystem::path& sysfsRoot,
                                   PowerSource source, bool dryRun);

std::filesystem::path helperExecutable();
std::expected<void, Error> helperProfileSet(std::string_view name);

bool callerAllowed();
std::expected<void, Error> helperGpuOff(const GpuPaths& paths);
std::expected<void, Error> helperGpuOn(const GpuPaths& paths);
std::expected<void, Error> helperPmSet(const std::filesystem::path& sysfsRoot,
                                       std::string_view key, std::string_view value);
std::expected<void, Error> helperUsbAutosuspend(const std::filesystem::path& sysfsRoot,
                                                bool autosuspend);

}
