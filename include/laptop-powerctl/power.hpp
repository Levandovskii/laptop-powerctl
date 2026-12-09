#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <sys/types.h>

#include "laptop-powerctl/config.hpp"
#include "laptop-powerctl/error.hpp"

namespace laptop_powerctl {

enum class PowerSource : std::uint8_t { Ac, Battery, Unknown };
enum class GpuAction : std::uint8_t { On, Off, Keep };

std::optional<std::filesystem::path> findPowerSupply(const std::filesystem::path& sysfsRoot,
                                                     std::string_view type);
std::optional<std::filesystem::path> findAcSupply(const std::filesystem::path& sysfsRoot);
PowerSource powerSourceOf(const std::filesystem::path& sysfsRoot);
std::string_view sourceName(PowerSource source);
std::string_view profileFor(const Config& config, PowerSource source);
std::expected<void, Error> applyProfile(const Config& config, PowerSource source, bool dryRun);
GpuAction gpuActionFor(const Config& config, PowerSource source);
std::string_view gpuActionName(GpuAction action);
std::expected<void, Error> applyPolicy(const Config& config,
                                       const std::filesystem::path& sysfsRoot,
                                       PowerSource source,
                                       bool dryRun);
std::expected<void, Error> applyPolicyWithUid(const Config& config,
                                              const std::filesystem::path& sysfsRoot,
                                              PowerSource source,
                                              bool dryRun,
                                              uid_t effectiveUid);
void printPolicy(const Config& config, PowerSource source, bool json);

}
