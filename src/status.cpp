#include "powerctl/status.hpp"

#include <charconv>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>

#include "powerctl/color.hpp"
#include "powerctl/exec.hpp"
#include "powerctl/json.hpp"
#include "powerctl/niri.hpp"
#include "powerctl/sysfs.hpp"

namespace powerctl {
namespace {

std::optional<int> toInt(std::string_view text) {
    int value{};
    const auto [pointer, error] =
        std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || pointer != text.data() + text.size())
        return std::nullopt;
    return value;
}

std::string sourceName(bool online) { return online ? "ac" : "battery"; }

std::optional<std::string> readOr(const std::filesystem::path& root, std::string_view path) {
    auto value = readSysfs(root, path);
    if (!value)
        return std::nullopt;
    return *value;
}

std::string optionalNumber(const std::optional<int>& value) {
    return value ? std::to_string(*value) : "null";
}

std::string optionalString(const std::optional<std::string>& value) {
    return value ? std::format("\"{}\"", jsonEscape(*value)) : "null";
}

std::string optionalText(const std::string& value) {
    return value.empty() ? "null" : std::format("\"{}\"", jsonEscape(value));
}

}

std::expected<void, Error> printStatus(const Config& config,
                                      const std::filesystem::path& sysfsRoot, bool json) {
    (void)config;
    const auto online = readSysfs(sysfsRoot, "class/power_supply/ADP0/online");
    const auto capacity = readOr(sysfsRoot, "class/power_supply/BAT0/capacity");
    const auto state = readOr(sysfsRoot, "class/power_supply/BAT0/status");
    const auto profile = captureLine("powerprofilesctl get 2>/dev/null");
    const auto chargeTypes = readOr(sysfsRoot, "class/power_supply/BAT0/charge_types");
    const auto output = currentOutput();
    const auto gpuLoaded = sysfsExists(sysfsRoot, "module/nvidia_drm") ||
                           sysfsExists(sysfsRoot, "module/nvidia");

    if (json) {
        std::string refresh{"null"};
        if (output && output->refreshHz)
            refresh = std::format("{}", *output->refreshHz);
        std::println(
            "{{\"source\":\"{}\",\"capacity\":{},\"state\":{},\"profile\":{},\"gpu\":\"{}\","
            "\"charge_types\":{},\"mode\":{},\"refresh_hz\":{}}}",
            online ? sourceName(*online == "1") : "unknown",
            capacity ? optionalNumber(toInt(*capacity)) : "null",
            optionalString(state),
            optionalString(profile ? std::optional<std::string>{*profile} : std::nullopt),
            gpuLoaded ? "loaded" : "unloaded",
            optionalString(chargeTypes),
            output ? optionalText(output->mode) : "null",
            refresh);
        return {};
    }

    const bool ac = online && *online == "1";
    std::println("source: {}",
                 online ? paintOut(sourceName(ac), ac ? COLOR_GREEN : COLOR_YELLOW)
                        : paintOut("unknown", COLOR_DIM));
    std::println("capacity: {}", capacity.value_or("unknown"));
    const std::string stateText = state.value_or("unknown");
    const bool goodState = stateText == "Full" || stateText == "Charging";
    std::println("state: {}", paintOut(stateText, goodState ? COLOR_GREEN : COLOR_YELLOW));
    const std::string profileText = profile.value_or("unknown");
    std::string_view profileColor = COLOR_DIM;
    if (profileText == "performance")
        profileColor = COLOR_CYAN;
    else if (profileText == "balanced")
        profileColor = COLOR_DIM;
    else if (profileText == "power-saver")
        profileColor = COLOR_GREEN;
    std::println("profile: {}", paintOut(profileText, profileColor));
    std::println("drm: {}", gpuLoaded ? paintOut(std::string{markerOn()} + " loaded", COLOR_YELLOW)
                                      : paintOut(std::string{markerOff()} + " unloaded", COLOR_GREEN));
    std::println("charge_types: {}", chargeTypes.value_or("absent"));
    std::println("mode: {}", output ? output->modeLine : "unknown");
    return {};
}

}
