#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "niri-powerctl/config.hpp"
#include "niri-powerctl/error.hpp"
#include "niri-powerctl/niri.hpp"

namespace niri_powerctl {

std::optional<std::string> activeChargeType(std::string_view rawTypes);
std::string formatMode(const OutputState& output);

std::expected<void, Error>
printStatus(const Config& config, const std::filesystem::path& sysfsRoot, bool json);

}
