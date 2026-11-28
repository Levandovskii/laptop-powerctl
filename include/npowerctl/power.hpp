#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

#include "npowerctl/config.hpp"
#include "npowerctl/error.hpp"

namespace npowerctl {

enum class PowerSource : std::uint8_t { Ac, Battery, Unknown };

PowerSource powerSourceOf(const std::filesystem::path& sysfsRoot);
std::string_view sourceName(PowerSource source);
std::string_view profileFor(const Config& config, PowerSource source);
std::expected<void, Error> applyProfile(const Config& config, PowerSource source, bool dryRun);
bool powerShouldUnloadGpu(const Config& config, bool sessionIsEco);
std::expected<void, Error> applyPolicy(const Config& config,
                                       const std::filesystem::path& sysfsRoot,
                                       PowerSource source,
                                       bool dryRun);
void printPolicy(const Config& config, PowerSource source, bool json);

} // namespace npowerctl
