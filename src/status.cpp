#include "powerctl/status.hpp"

#include <array>
#include <charconv>
#include <cmath>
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

std::string capacityText(const std::optional<int>& value) {
    if (!value)
        return "unknown";
    return std::format("{}%", *value);
}

std::string_view chargeColor(std::string_view type) {
    if (type == "Fast")
        return COLOR_YELLOW;
    if (type == "Long_Life")
        return COLOR_GREEN;
    return COLOR_DIM;
}

std::string chargeLabel(std::string_view type) {
    if (type == "Fast")
        return "fast (rapid charge)";
    if (type == "Long_Life")
        return "long life (~60%)";
    if (type == "Standard")
        return "standard";
    return std::string{type};
}

std::string_view capacityColor(int percent) {
    if (percent < 15)
        return COLOR_RED;
    if (percent < 30)
        return COLOR_YELLOW;
    return COLOR_GREEN;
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

std::optional<std::string> activeChargeType(std::string_view rawTypes) {
    const auto open = rawTypes.find('[');
    if (open == std::string_view::npos)
        return rawTypes.empty() ? std::nullopt : std::optional<std::string>{std::string{rawTypes}};
    const auto close = rawTypes.find(']', open);
    if (close == std::string_view::npos)
        return std::nullopt;
    return std::string{rawTypes.substr(open + 1, close - open - 1)};
}

std::string formatMode(const OutputState& output) {
    if (output.mode.empty())
        return output.modeLine.empty() ? "unknown" : output.modeLine;
    const auto separator = output.mode.find('@');
    const auto geometry = output.mode.substr(0, separator);
    if (!output.refreshHz || separator == std::string::npos)
        return output.mode;
    const auto refresh = static_cast<long>(std::lround(*output.refreshHz));
    return std::format("{} @ {} Hz", geometry, refresh);
}

std::expected<void, Error> printStatus(const Config& config,
                                      const std::filesystem::path& sysfsRoot, bool json) {
    const auto online = readSysfs(sysfsRoot, "class/power_supply/ADP0/online");
    const auto capacity = readOr(sysfsRoot, "class/power_supply/BAT0/capacity");
    const auto state = readOr(sysfsRoot, "class/power_supply/BAT0/status");
    const std::array<std::string, 2> command{"powerprofilesctl", "get"};
    const auto profileLine = runCaptured(command);
    std::optional<std::string> profile;
    if (profileLine && profileLine->status == 0) {
        std::string text = profileLine->text;
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
            text.pop_back();
        if (!text.empty())
            profile = text;
    }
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
            "\"charge_types\":{},\"charge_type\":{},\"mode\":{},\"refresh_hz\":{}}}",
            online ? sourceName(*online == "1") : "unknown",
            capacity ? optionalNumber(toInt(*capacity)) : "null",
            optionalString(state),
            optionalString(profile ? std::optional<std::string>{*profile} : std::nullopt),
            gpuLoaded ? "loaded" : "unloaded",
            optionalString(chargeTypes),
            chargeTypes ? optionalString(activeChargeType(*chargeTypes)) : "null",
            output ? optionalText(output->mode) : "null",
            refresh);
        return {};
    }

    const bool ac = online && *online == "1";
    std::println("source: {}",
                 online ? paintOut(sourceName(ac), ac ? COLOR_GREEN : COLOR_YELLOW)
                        : paintOut("unknown", COLOR_DIM));
    if (const auto percent = capacity ? toInt(*capacity) : std::nullopt)
        std::println("capacity: {}", paintOut(capacityText(percent), capacityColor(*percent)));
    else
        std::println("capacity: unknown");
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
    if (chargeTypes) {
        if (const auto type = activeChargeType(*chargeTypes))
            std::println("charge_type: {}", paintOut(chargeLabel(*type), chargeColor(*type)));
        else
            std::println("charge_type: {}", *chargeTypes);
    } else {
        std::println("charge_type: absent");
    }
    const std::string expectedMode = ac ? config.acMode : config.batteryMode;
    const bool modeMatches = output && output->mode == expectedMode;
    std::println("mode: {}", output ? paintOut(formatMode(*output),
                                              modeMatches ? COLOR_GREEN : COLOR_YELLOW)
                                   : paintOut("unknown", COLOR_DIM));
    return {};
}

}
