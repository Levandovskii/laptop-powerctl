#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "niri-powerctl/error.hpp"

namespace niri_powerctl {

std::optional<std::string> activeChargeType(std::string_view rawTypes);

std::expected<void, Error> printStatus(const std::filesystem::path& sysfsRoot, bool json);

}
