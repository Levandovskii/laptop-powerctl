#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "niri-powerctl/config.hpp"
#include "niri-powerctl/error.hpp"
#include "niri-powerctl/gpu.hpp"
#include "niri-powerctl/power.hpp"

namespace niri_powerctl {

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

void sanitizeEnvironment();
bool callerAllowed();
std::expected<void, Error> helperGpuOff(const GpuPaths& paths);
std::expected<void, Error> helperGpuOn(const GpuPaths& paths);
std::expected<void, Error>
helperPmSet(const std::filesystem::path& sysfsRoot, std::string_view key, std::string_view value);
std::expected<void, Error> helperUsbAutosuspend(const std::filesystem::path& sysfsRoot,
                                                bool autosuspend);

}
