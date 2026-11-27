#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

#include "powerctl/error.hpp"

namespace powerctl {

std::string_view sessionContent(bool eco);
std::expected<void, Error> sessionWrite(const std::filesystem::path& include, bool eco);
bool sessionIsEco(const std::filesystem::path& include);
std::filesystem::path sessionIncludePath();

} // namespace powerctl
