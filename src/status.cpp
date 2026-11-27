#include "powerctl/status.hpp"

#include <charconv>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>

#include "powerctl/exec.hpp"
#include "powerctl/json.hpp"
#include "powerctl/sysfs.hpp"

namespace powerctl {
namespace {

std::optional<double> toDouble(std::string_view text) {
    double value{};
    const auto* begin = text.data();
    const auto* end = text.data() + text.size();
    const auto [pointer, error] = std::from_chars(begin, end, value);
    if (error != std::errc{} || pointer != end)
        return std::nullopt;
    return value;
}

std::optional<int> toInt(std::string_view text) {
    int value{};
    const auto* begin = text.data();
    const auto* end = text.data() + text.size();
    const auto [pointer, error] = std::from_chars(begin, end, value);
    if (error != std::errc{} || pointer != end)
        return std::nullopt;
    return value;
}

std::string trimSpaces(std::string_view text) {
    const auto first = text.find_first_not_of(' ');
    if (first == std::string_view::npos)
        return {};
    const auto last = text.find_last_not_of(' ');
    return std::string{text.substr(first, last - first + 1)};
}

std::string sourceName(bool online) { return online ? "ac" : "battery"; }

std::optional<std::string> readOr(const std::filesystem::path& root, std::string_view path) {
    auto value = readSysfs(root, path);
    if (!value)
        return std::nullopt;
    return *value;
}

std::optional<std::string> rawModeLine() {
    auto output = captureOutput("niri msg outputs 2>/dev/null");
    if (!output)
        return std::nullopt;
    constexpr std::string_view NEEDLE{"Current mode:"};
    const auto position = output->find(NEEDLE);
    if (position == std::string::npos)
        return std::nullopt;
    auto start = position + NEEDLE.size();
    while (start < output->size() && (*output)[start] == ' ')
        start++;
    auto end = output->find('\n', start);
    std::string line = output->substr(start, end == std::string::npos ? std::string::npos
                                                                     : end - start);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
        line.pop_back();
    if (line.empty())
        return std::nullopt;
    return line;
}

struct ModeInfo {
    std::string mode;
    std::optional<double> refreshHz;
};

std::optional<ModeInfo> parseMode(std::string_view line) {
    const auto at = line.find('@');
    if (at == std::string_view::npos)
        return std::nullopt;
    const auto left = trimSpaces(line.substr(0, at));
    auto right = line.substr(at + 1);
    while (!right.empty() && right.front() == ' ')
        right.remove_prefix(1);
    const auto space = right.find(' ');
    if (space != std::string_view::npos)
        right = right.substr(0, space);
    const auto refresh = trimSpaces(right);
    if (left.empty() || refresh.empty())
        return std::nullopt;
    ModeInfo info;
    info.mode = std::format("{}@{}", left, refresh);
    info.refreshHz = toDouble(refresh);
    return info;
}

std::string optionalNumber(const std::optional<int>& value) {
    return value ? std::to_string(*value) : "null";
}

std::string optionalString(const std::optional<std::string>& value) {
    return value ? std::format("\"{}\"", jsonEscape(*value)) : "null";
}

}

std::expected<void, Error> printStatus(const Config& config,
                                      const std::filesystem::path& sysfsRoot, bool json) {
    const auto online = readSysfs(sysfsRoot, "class/power_supply/ADP0/online");
    const auto capacity = readOr(sysfsRoot, "class/power_supply/BAT0/capacity");
    const auto state = readOr(sysfsRoot, "class/power_supply/BAT0/status");
    const auto profile = captureLine("powerprofilesctl get 2>/dev/null");
    const auto chargeTypes = readOr(sysfsRoot, "class/power_supply/BAT0/charge_types");
    const auto modeLine = rawModeLine();
    const auto gpuLoaded = sysfsExists(sysfsRoot, "module/nvidia_drm");

    if (json) {
        const auto mode = modeLine ? parseMode(*modeLine) : std::nullopt;
        std::string output = std::format(
            "{{\"source\":\"{}\",\"capacity\":{},\"state\":{},\"profile\":{},\"gpu\":\"{}\","
            "\"charge_types\":{},\"mode\":{},\"refresh_hz\":{}}}",
            online ? sourceName(*online == "1") : "unknown",
            capacity ? optionalNumber(toInt(*capacity)) : "null",
            optionalString(state),
            optionalString(profile ? std::optional<std::string>{*profile} : std::nullopt),
            gpuLoaded ? "loaded" : "unloaded",
            optionalString(chargeTypes),
            mode ? optionalString(mode->mode) : "null",
            mode && mode->refreshHz ? std::format("{}", *mode->refreshHz) : "null");
        std::println("{}", output);
        return {};
    }

    std::println("source: {}", online ? sourceName(*online == "1") : "unknown");
    std::println("capacity: {}", capacity.value_or("unknown"));
    std::println("state: {}", state.value_or("unknown"));
    std::println("profile: {}", profile.value_or("unknown"));
    std::println("drm: {}", gpuLoaded ? "loaded" : "unloaded");
    std::println("charge_types: {}", chargeTypes.value_or("absent"));
    std::println("mode: {}", modeLine.value_or("unknown"));
    (void)config;
    return {};
}

}
