#include "niri-powerctl/status.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>

#include "niri-powerctl/color.hpp"
#include "niri-powerctl/display.hpp"
#include "niri-powerctl/exec.hpp"
#include "niri-powerctl/gpu.hpp"
#include "niri-powerctl/json.hpp"
#include "niri-powerctl/niri.hpp"
#include "niri-powerctl/power.hpp"
#include "niri-powerctl/sysfs.hpp"

namespace niri_powerctl {
namespace {

std::optional<int> toInt(std::string_view text) {
    int value{};
    const auto [pointer, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || pointer != text.data() + text.size())
        return std::nullopt;
    return value;
}

std::string_view sourceName(bool online) {
    return online ? "ac" : "battery";
}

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

std::string optionalText(std::string_view value) {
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
    const auto refresh = std::lround(*output.refreshHz);
    return std::format("{} @ {} Hz", geometry, refresh);
}

struct StatusReport {
    std::optional<std::string> online;
    std::optional<std::string> capacity;
    std::optional<std::string> state;
    std::optional<std::string> profile;
    std::optional<std::string> chargeTypes;
    std::optional<OutputState> output;
    std::string gpu;
};

std::optional<std::string> trimLine(std::string text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
        text.pop_back();
    if (text.empty())
        return std::nullopt;
    return text;
}

StatusReport collectStatus(const std::filesystem::path& sysfsRoot) {
    StatusReport report;
    if (const auto mains = findPowerSupply(sysfsRoot, "Mains"))
        report.online = readOr(sysfsRoot, (*mains / "online").string());
    if (const auto battery = findPowerSupply(sysfsRoot, "Battery")) {
        report.capacity = readOr(sysfsRoot, (*battery / "capacity").string());
        report.state = readOr(sysfsRoot, (*battery / "status").string());
        report.chargeTypes = readOr(sysfsRoot, (*battery / "charge_types").string());
    }
    const std::array<std::string, 2> command{"powerprofilesctl", "get"};
    const auto captured = runCaptured(command);
    if (captured && captured->status == 0)
        report.profile = trimLine(captured->text);
    if (auto output = currentOutput(); output)
        report.output = *output;
    GpuPaths gpuPaths;
    gpuPaths.sysfsRoot = sysfsRoot;
    const GpuDevice device = gpuDetect(gpuPaths);
    if (device.vendor == GpuVendor::None) {
        report.gpu = "none";
    } else if (device.vendor == GpuVendor::Nvidia) {
        report.gpu = std::string{gpuStateName(gpuStateOf(gpuPaths))};
    } else {
        report.gpu = device.runtimeStatus.empty() ? "unknown" : device.runtimeStatus;
    }
    return report;
}

void printJsonStatus(const StatusReport& report) {
    std::string refresh{"null"};
    if (report.output && report.output->refreshHz)
        refresh = std::format("{}", *report.output->refreshHz);
    std::println("{{\"source\":\"{}\",\"capacity\":{},\"state\":{},\"profile\":{},\"gpu\":\"{}\","
                 "\"charge_types\":{},\"charge_type\":{},\"mode\":{},\"refresh_hz\":{}}}",
                 report.online ? sourceName(*report.online == "1") : "unknown",
                 report.capacity ? optionalNumber(toInt(*report.capacity)) : "null",
                 optionalString(report.state),
                 optionalString(report.profile),
                 report.gpu,
                 optionalString(report.chargeTypes),
                 report.chargeTypes ? optionalString(activeChargeType(*report.chargeTypes))
                                    : "null",
                 report.output ? optionalText(report.output->mode) : "null",
                 refresh);
}

std::string_view profileColor(std::string_view profile) {
    if (profile == "performance")
        return COLOR_CYAN;
    if (profile == "power-saver")
        return COLOR_GREEN;
    return COLOR_DIM;
}

void printHumanStatus(const StatusReport& report, const Config& config) {
    const bool onAc = report.online && *report.online == "1";
    std::println("source: {}",
                 report.online ? paintOut(sourceName(onAc), onAc ? COLOR_GREEN : COLOR_YELLOW)
                               : paintOut("unknown", COLOR_DIM));

    if (const auto percent = report.capacity ? toInt(*report.capacity) : std::nullopt)
        std::println("capacity: {}", paintOut(capacityText(percent), capacityColor(*percent)));
    else
        std::println("capacity: unknown");

    const std::string stateText = report.state.value_or("unknown");
    const bool goodState = stateText == "Full" || stateText == "Charging";
    std::println("state: {}", paintOut(stateText, goodState ? COLOR_GREEN : COLOR_YELLOW));

    const std::string profileText = report.profile.value_or("unknown");
    std::println("profile: {}", paintOut(profileText, profileColor(profileText)));

    const bool gpuActive =
        report.gpu == "loaded" || report.gpu == "partial" || report.gpu == "active";
    std::println("gpu: {}",
                 gpuActive ? paintOut(std::string{markerOn()} + " " + report.gpu, COLOR_YELLOW)
                           : paintOut(std::string{markerOff()} + " " + report.gpu, COLOR_GREEN));

    if (!report.chargeTypes) {
        std::println("charge_type: absent");
    } else if (const auto type = activeChargeType(*report.chargeTypes)) {
        std::println("charge_type: {}", paintOut(chargeLabel(*type), chargeColor(*type)));
    } else {
        std::println("charge_type: {}", *report.chargeTypes);
    }

    const auto resolved = resolveDisplay(config);
    std::string expectedMode;
    if (resolved)
        expectedMode = onAc ? resolved->acMode : resolved->batteryMode;
    const bool modeMatches = report.output && report.output->mode == expectedMode;
    std::println("mode: {}",
                 report.output ? paintOut(formatMode(*report.output),
                                          modeMatches ? COLOR_GREEN : COLOR_YELLOW)
                               : paintOut("unknown", COLOR_DIM));
}

std::expected<void, Error>
printStatus(const Config& config, const std::filesystem::path& sysfsRoot, bool json) {
    const StatusReport report = collectStatus(sysfsRoot);
    if (json)
        printJsonStatus(report);
    else
        printHumanStatus(report, config);
    return {};
}
}
