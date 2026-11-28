#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "npowerctl/config.hpp"
#include "npowerctl/error.hpp"
#include "npowerctl/niri.hpp"

namespace npowerctl {

std::optional<std::string> activeChargeType(std::string_view rawTypes);
std::string formatMode(const OutputState& output);

std::expected<void, Error>
printStatus(const Config& config, const std::filesystem::path& sysfsRoot, bool json);

} // namespace npowerctl
