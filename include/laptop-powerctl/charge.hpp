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
    std::optional<int> limit;
    std::optional<int> start;
};

struct ConservationDevice {
    std::string name;
    bool enabled;
};

bool chargeNameValid(std::string_view name);
std::expected<ChargeDevice, Error> chargeDevice(const std::filesystem::path& sysfsRoot);
std::expected<void, Error>
chargeLimitWrite(const std::filesystem::path& sysfsRoot, std::string_view name, int percent);
std::expected<void, Error> helperChargeSet(const std::filesystem::path& sysfsRoot,
                                           std::string_view name,
                                           std::string_view percent);

bool conservationNameValid(std::string_view name);
std::expected<ConservationDevice, Error> conservationDevice(const std::filesystem::path& sysfsRoot);
std::expected<void, Error>
conservationWrite(const std::filesystem::path& sysfsRoot, std::string_view name, bool enabled);
std::expected<void, Error> helperConservationSet(const std::filesystem::path& sysfsRoot,
                                                 std::string_view name,
                                                 std::string_view value);

}
