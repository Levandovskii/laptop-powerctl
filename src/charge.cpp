#include "laptop-powerctl/charge.hpp"

#include <optional>
#include <string>
#include <string_view>

#include "laptop-powerctl/sysfs.hpp"

namespace laptop_powerctl {
namespace {

bool percentValue(int value) {
    return value >= 0 && value <= 100;
}

}

bool chargeNameValid(std::string_view name) {
    return sysfsNameValid(name, "_-");
}

std::expected<ChargeDevice, Error> chargeDevice(const std::filesystem::path& sysfsRoot) {
    std::optional<std::string> battery;
    for (const auto& name : sysfsEntryNames(sysfsRoot / "class/power_supply")) {
        const auto type = readSysfs(
            sysfsRoot, (std::filesystem::path{"class/power_supply"} / name / "type").string());
        if (type && *type == "Battery") {
            battery = name;
            break;
        }
    }
    if (!battery)
        return std::unexpected(Error::Unsupported);
    std::optional<int> limit;
    if (const auto value = sysfsReadInt(sysfsRoot,
                                        (std::filesystem::path{"class/power_supply"} / *battery /
                                         "charge_control_end_threshold")
                                            .string());
        value && percentValue(*value))
        limit = value;
    std::optional<int> start;
    if (const auto value = sysfsReadInt(sysfsRoot,
                                        (std::filesystem::path{"class/power_supply"} / *battery /
                                         "charge_control_start_threshold")
                                            .string());
        value && percentValue(*value))
        start = value;
    return ChargeDevice{
        .name = *battery,
        .limit = limit,
        .start = start,
    };
}

std::expected<void, Error>
chargeLimitWrite(const std::filesystem::path& sysfsRoot, std::string_view name, int percent) {
    if (!chargeNameValid(name))
        return std::unexpected(Error::Invalid);
    if (percent < 1 || percent > 100)
        return std::unexpected(Error::Invalid);
    return writeSysfs(sysfsRoot,
                      (std::filesystem::path{"class/power_supply"} / std::string{name} /
                       "charge_control_end_threshold")
                          .string(),
                      std::to_string(percent));
}

std::expected<void, Error> helperChargeSet(const std::filesystem::path& sysfsRoot,
                                           std::string_view name,
                                           std::string_view percent) {
    const auto value = parseInt(percent);
    if (!value)
        return std::unexpected(Error::Invalid);
    return chargeLimitWrite(sysfsRoot, name, *value);
}

bool conservationNameValid(std::string_view name) {
    return sysfsNameValid(name, "_:.-");
}

std::expected<ConservationDevice, Error>
conservationDevice(const std::filesystem::path& sysfsRoot) {
    for (const auto& name : sysfsEntryNames(sysfsRoot / "bus/platform/devices")) {
        const auto value = sysfsReadInt(
            sysfsRoot,
            (std::filesystem::path{"bus/platform/devices"} / name / "conservation_mode").string());
        if (!value || (*value != 0 && *value != 1))
            continue;
        return ConservationDevice{
            .name = name,
            .enabled = *value == 1,
        };
    }
    return std::unexpected(Error::Unsupported);
}

std::expected<void, Error>
conservationWrite(const std::filesystem::path& sysfsRoot, std::string_view name, bool enabled) {
    if (!conservationNameValid(name))
        return std::unexpected(Error::Invalid);
    return writeSysfs(
        sysfsRoot,
        (std::filesystem::path{"bus/platform/devices"} / std::string{name} / "conservation_mode")
            .string(),
        enabled ? "1" : "0");
}

std::expected<void, Error> helperConservationSet(const std::filesystem::path& sysfsRoot,
                                                 std::string_view name,
                                                 std::string_view value) {
    if (value != "on" && value != "off")
        return std::unexpected(Error::Invalid);
    return conservationWrite(sysfsRoot, name, value == "on");
}

}
