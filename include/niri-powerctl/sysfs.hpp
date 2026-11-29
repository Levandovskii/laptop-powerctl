#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

#include "niri-powerctl/error.hpp"

namespace niri_powerctl {

std::expected<std::string, Error> readSysfs(const std::filesystem::path& root,
                                            std::string_view relativePath);
std::expected<void, Error> writeSysfs(const std::filesystem::path& root,
                                      std::string_view relativePath,
                                      std::string_view value);
bool sysfsExists(const std::filesystem::path& root, std::string_view relativePath);

}
