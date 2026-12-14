#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "laptop-powerctl/error.hpp"

namespace laptop_powerctl {

std::expected<std::string, Error> readSysfs(const std::filesystem::path& root,
                                            std::string_view relativePath);
std::expected<void, Error> writeSysfs(const std::filesystem::path& root,
                                      std::string_view relativePath,
                                      std::string_view value);
bool sysfsExists(const std::filesystem::path& root, std::string_view relativePath);
std::optional<int> parseInt(std::string_view text);
std::optional<int> sysfsReadInt(const std::filesystem::path& root, std::string_view relativePath);
std::vector<std::string> sysfsEntryNames(const std::filesystem::path& directory);
bool sysfsNameValid(std::string_view name, std::string_view extraChars);

}
