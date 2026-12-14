#include "laptop-powerctl/charge.hpp"

#include <algorithm>
#include <charconv>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "laptop-powerctl/sysfs.hpp"

namespace laptop_powerctl {
namespace {

const std::filesystem::path SUPPLY_DIR{"class/power_supply"};
const std::filesystem::path PLATFORM_DIR{"bus/platform/devices"};
const std::string END_THRESHOLD{"charge_control_end_threshold"};
const std::string START_THRESHOLD{"charge_control_start_threshold"};
const std::string CONSERVATION_MODE{"conservation_mode"};
constexpr std::size_t MAX_NAME_LENGTH{64};

std::optional<int> readNumber(const std::filesystem::path& root, const std::string& relativePath) {
    const auto text = readSysfs(root, relativePath);
    if (!text)
        return std::nullopt;
    int value{};
    const auto [pointer, error] = std::from_chars(text->data(), text->data() + text->size(), value);
    if (error != std::errc{} || pointer != text->data() + text->size())
        return std::nullopt;
    return value;
}

bool percentValue(int value) {
    return value >= 0 && value <= 100;
}

bool nameValid(std::string_view name, std::string_view extra) {
    if (name.empty() || name.size() > MAX_NAME_LENGTH || name.front() == '.')
        return false;
    return std::ranges::all_of(name, [extra](char symbol) {
        return (symbol >= 'a' && symbol <= 'z') || (symbol >= 'A' && symbol <= 'Z') ||
               (symbol >= '0' && symbol <= '9') || extra.find(symbol) != std::string_view::npos;
    });
}

std::vector<std::string> entryNames(const std::filesystem::path& directory) {
    std::vector<std::string> names;
    std::error_code error;
    std::filesystem::directory_iterator iterator{directory, error};
    if (error)
        return names;
    for (const auto& entry : iterator)
        names.push_back(entry.path().filename().string());
    std::ranges::sort(names);
    return names;
}

}

bool chargeNameValid(std::string_view name) {
    return nameValid(name, "_-");
}

std::expected<ChargeDevice, Error> chargeDevice(const std::filesystem::path& sysfsRoot) {
    std::optional<std::string> battery;
    for (const auto& name : entryNames(sysfsRoot / SUPPLY_DIR)) {
        const auto type = readSysfs(sysfsRoot, (SUPPLY_DIR / name / "type").string());
        if (type && *type == "Battery") {
            battery = name;
            break;
        }
    }
    if (!battery)
        return std::unexpected(Error::Unsupported);
    std::optional<int> limit;
    if (const auto value = readNumber(sysfsRoot, (SUPPLY_DIR / *battery / END_THRESHOLD).string());
        value && percentValue(*value))
        limit = value;
    std::optional<int> start;
    if (const auto value =
            readNumber(sysfsRoot, (SUPPLY_DIR / *battery / START_THRESHOLD).string());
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
                      (SUPPLY_DIR / std::string{name} / END_THRESHOLD).string(),
                      std::to_string(percent));
}

std::expected<void, Error> helperChargeSet(const std::filesystem::path& sysfsRoot,
                                           std::string_view name,
                                           std::string_view percent) {
    int value{};
    const auto [pointer, error] =
        std::from_chars(percent.data(), percent.data() + percent.size(), value);
    if (error != std::errc{} || pointer != percent.data() + percent.size())
        return std::unexpected(Error::Invalid);
    return chargeLimitWrite(sysfsRoot, name, value);
}

bool conservationNameValid(std::string_view name) {
    return nameValid(name, "_:.-");
}

std::expected<ConservationDevice, Error>
conservationDevice(const std::filesystem::path& sysfsRoot) {
    for (const auto& name : entryNames(sysfsRoot / PLATFORM_DIR)) {
        const auto value =
            readNumber(sysfsRoot, (PLATFORM_DIR / name / CONSERVATION_MODE).string());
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
    return writeSysfs(sysfsRoot,
                      (PLATFORM_DIR / std::string{name} / CONSERVATION_MODE).string(),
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
