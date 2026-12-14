#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "laptop-powerctl/error.hpp"

namespace laptop_powerctl {

struct ChargeDevice {
    std::string name;
    int limit;
    std::optional<int> start;
};

bool chargeNameValid(std::string_view name);
std::expected<ChargeDevice, Error> chargeDevice(const std::filesystem::path& sysfsRoot);
std::expected<void, Error>
chargeLimitWrite(const std::filesystem::path& sysfsRoot, std::string_view name, int percent);
std::expected<void, Error> helperChargeSet(const std::filesystem::path& sysfsRoot,
                                           std::string_view name,
                                           std::string_view percent);

}
