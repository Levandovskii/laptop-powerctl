#pragma once

#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

#include "niri-powerctl/error.hpp"

namespace niri_powerctl {

std::string sessionContent(bool eco, std::span<const std::string> nodes);
std::expected<void, Error>
sessionWrite(const std::filesystem::path& include, bool eco, std::span<const std::string> nodes);
bool sessionIsEco(const std::filesystem::path& include);
std::filesystem::path sessionIncludePath();

}
