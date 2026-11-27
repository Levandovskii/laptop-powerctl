#pragma once

#include <expected>
#include <filesystem>
#include <string>

#include "powerctl/error.hpp"

namespace powerctl {

std::string sessionContent(bool eco);
std::expected<void, Error> sessionWrite(const std::filesystem::path& include, bool eco);
bool sessionIsEco(const std::filesystem::path& include);
std::filesystem::path sessionIncludePath();

}
