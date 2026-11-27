#include "powerctl/status.hpp"

#include <charconv>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>

#include "powerctl/exec.hpp"
#include "powerctl/json.hpp"
#include "powerctl/niri.hpp"
#include "powerctl/sysfs.hpp"
#include "powerctl/watch.hpp"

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
    const auto watchPid = watchRunning(watchLockPath());

    if (json) {
        std::string refresh{"null"};
        if (output && output->refreshHz)
            refresh = std::format("{}", *output->refreshHz);
        std::println(
            "{{\"source\":\"{}\",\"capacity\":{},\"state\":{},\"profile\":{},\"gpu\":\"{}\","
            "\"charge_types\":{},\"mode\":{},\"refresh_hz\":{},\"watch\":{}}}",
            online ? sourceName(*online == "1") : "unknown",
            capacity ? optionalNumber(toInt(*capacity)) : "null",
            optionalString(state),
            optionalString(profile ? std::optional<std::string>{*profile} : std::nullopt),
            gpuLoaded ? "loaded" : "unloaded",
            optionalString(chargeTypes),
            output ? optionalText(output->mode) : "null",
            refresh,
            watchPid ? std::to_string(*watchPid) : "null");
        return {};
    }

    std::println("source: {}", online ? sourceName(*online == "1") : "unknown");
    std::println("capacity: {}", capacity.value_or("unknown"));
    std::println("state: {}", state.value_or("unknown"));
    std::println("profile: {}", profile.value_or("unknown"));
    std::println("drm: {}", gpuLoaded ? "loaded" : "unloaded");
    std::println("charge_types: {}", chargeTypes.value_or("absent"));
    std::println("mode: {}", output ? output->modeLine : "unknown");
    if (watchPid)
        std::println("watch: pid {}", *watchPid);
    else
        std::println("watch: not running");
    return {};
}

}
