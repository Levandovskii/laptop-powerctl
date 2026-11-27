#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "powerctl/config.hpp"
#include "powerctl/error.hpp"
#include "powerctl/niri.hpp"

namespace powerctl {

std::optional<std::string> activeChargeType(std::string_view rawTypes);
std::string formatMode(const OutputState& output);

std::expected<void, Error>
printStatus(const Config& config, const std::filesystem::path& sysfsRoot, bool json);

} // namespace powerctl
