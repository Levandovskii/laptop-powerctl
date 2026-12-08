#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

#include "laptop-powerctl/error.hpp"

namespace laptop_powerctl {

std::expected<std::string, Error> readSysfs(const std::filesystem::path& root,
                                            std::string_view relativePath);
std::expected<void, Error> writeSysfs(const std::filesystem::path& root,
                                      std::string_view relativePath,
                                      std::string_view value);
bool sysfsExists(const std::filesystem::path& root, std::string_view relativePath);

}
