#include "laptop-powerctl/charge.hpp"

#include <algorithm>
#include <charconv>
#include <optional>
#include <string>
#include <vector>

#include "laptop-powerctl/sysfs.hpp"

namespace laptop_powerctl {
namespace {

const std::filesystem::path SUPPLY_DIR{"class/power_supply"};
const std::string END_THRESHOLD{"charge_control_end_threshold"};
const std::string START_THRESHOLD{"charge_control_start_threshold"};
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

std::vector<std::string> candidateNames(const std::filesystem::path& sysfsRoot) {
    std::vector<std::string> names;
    std::error_code error;
    std::filesystem::directory_iterator iterator{sysfsRoot / SUPPLY_DIR, error};
    if (error)
        return names;
    for (const auto& entry : iterator) {
        const auto name = entry.path().filename().string();
        const auto type = readSysfs(sysfsRoot, (SUPPLY_DIR / name / "type").string());
        if (!type || *type != "Battery")
            continue;
        if (!sysfsExists(sysfsRoot, (SUPPLY_DIR / name / END_THRESHOLD).string()))
            continue;
        names.push_back(name);
    }
    std::ranges::sort(names);
    return names;
}

}

bool chargeNameValid(std::string_view name) {
    if (name.empty() || name.size() > MAX_NAME_LENGTH)
        return false;
    return std::ranges::all_of(name, [](char symbol) {
        return (symbol >= 'a' && symbol <= 'z') || (symbol >= 'A' && symbol <= 'Z') ||
               (symbol >= '0' && symbol <= '9') || symbol == '_' || symbol == '-';
    });
}

std::expected<ChargeDevice, Error> chargeDevice(const std::filesystem::path& sysfsRoot) {
    const auto names = candidateNames(sysfsRoot);
    if (names.empty())
        return std::unexpected(Error::Unsupported);
    const std::string& name = names.front();
    const auto limit = readNumber(sysfsRoot, (SUPPLY_DIR / name / END_THRESHOLD).string());
    if (!limit || !percentValue(*limit))
        return std::unexpected(Error::Unsupported);
    std::optional<int> start;
    if (const auto value = readNumber(sysfsRoot, (SUPPLY_DIR / name / START_THRESHOLD).string());
        value && percentValue(*value))
        start = value;
    return ChargeDevice{
        .name = name,
        .limit = *limit,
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

}
