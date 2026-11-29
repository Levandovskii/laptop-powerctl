#pragma once

#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

#include "npowerctl/error.hpp"

namespace npowerctl {

std::string sessionContent(bool eco, std::span<const std::string> nodes);
std::expected<void, Error>
sessionWrite(const std::filesystem::path& include, bool eco, std::span<const std::string> nodes);
bool sessionIsEco(const std::filesystem::path& include);
std::filesystem::path sessionIncludePath();

}
