#pragma once

#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <filesystem>

#include "powerctl/config.hpp"
#include "powerctl/error.hpp"
#include "powerctl/niri.hpp"

namespace powerctl {

std::expected<void, Error>
printStatus(const Config& config, const std::filesystem::path& sysfsRoot, bool json);

}
