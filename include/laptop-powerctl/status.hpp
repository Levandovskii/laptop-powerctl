#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "laptop-powerctl/config.hpp"
#include "laptop-powerctl/error.hpp"

namespace laptop_powerctl {

std::optional<std::string> activeChargeType(std::string_view rawTypes);

std::expected<void, Error>
printStatus(const std::filesystem::path& sysfsRoot, const Config& config, bool json);

}
