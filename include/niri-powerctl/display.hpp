#pragma once

#include <expected>
#include <optional>
#include <string>
#include <vector>

#include "niri-powerctl/config.hpp"
#include "niri-powerctl/error.hpp"
#include "niri-powerctl/power.hpp"

namespace niri_powerctl {

struct ResolvedDisplay {
    std::string output;
    std::string acMode;
    std::string batteryMode;
};

std::optional<ResolvedDisplay> resolveDisplay(const Config& config);
std::vector<std::string> modeArgs(const ResolvedDisplay& display, PowerSource source);
std::vector<std::string> vrrArgs(const std::string& output, bool enabled);
std::expected<void, Error> applyDisplay(const Config& config, PowerSource source, bool dryRun);
std::expected<void, Error> setRefresh(const Config& config, double refreshHz, bool dryRun);
std::expected<void, Error> setVrr(const Config& config, bool enabled, bool dryRun);

}
