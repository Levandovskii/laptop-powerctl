#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

#include "npowerctl/error.hpp"

namespace npowerctl {

std::expected<std::string, Error> readSysfs(const std::filesystem::path& root,
                                            std::string_view relativePath);
std::expected<void, Error> writeSysfs(const std::filesystem::path& root,
                                      std::string_view relativePath,
                                      std::string_view value);
bool sysfsExists(const std::filesystem::path& root, std::string_view relativePath);

} // namespace npowerctl
