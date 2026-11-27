#pragma once

#include <expected>
#include <filesystem>

#include "powerctl/config.hpp"
#include "powerctl/error.hpp"

namespace powerctl {

std::expected<void, Error> printStatus(const Config& config,
                                      const std::filesystem::path& sysfsRoot, bool json);

}
