#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

#include "laptop-powerctl/error.hpp"

namespace laptop_powerctl {

struct BacklightDevice {
    std::string name;
    std::filesystem::path path;
    int current;
    int maximum;
};

std::expected<BacklightDevice, Error> backlightFind(const std::filesystem::path& sysfsRoot,
                                                    std::string_view override);
bool backlightNameValid(std::string_view name);
std::expected<void, Error>
backlightWrite(const std::filesystem::path& sysfsRoot, std::string_view name, int percent);

std::expected<void, Error> helperBrightnessSet(const std::filesystem::path& sysfsRoot,
                                               std::string_view name,
                                               std::string_view percent);

}
