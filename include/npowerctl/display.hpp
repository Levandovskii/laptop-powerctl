#pragma once

#include <expected>
#include <string>
#include <vector>

#include "npowerctl/config.hpp"
#include "npowerctl/error.hpp"
#include "npowerctl/power.hpp"

namespace npowerctl {

std::vector<std::string> modeArgs(const Config& config, PowerSource source);
std::vector<std::string> vrrArgs(const Config& config, PowerSource source);
std::expected<void, Error> applyDisplay(const Config& config, PowerSource source, bool dryRun);
std::expected<void, Error> setRefresh(const Config& config, double refreshHz, bool dryRun);
std::expected<void, Error> setVrr(const Config& config, bool enabled, bool dryRun);

} // namespace npowerctl
