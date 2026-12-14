#include "laptop-powerctl/status.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>

#include "laptop-powerctl/color.hpp"
#include "laptop-powerctl/exec.hpp"
#include "laptop-powerctl/gpu.hpp"
#include "laptop-powerctl/json.hpp"
#include "laptop-powerctl/log.hpp"
#include "laptop-powerctl/power.hpp"
#include "laptop-powerctl/sysfs.hpp"

namespace laptop_powerctl {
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

std::optional<std::int64_t> toInt64(std::string_view text) {
    std::int64_t value{};
    const auto [pointer, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || pointer != text.data() + text.size())
        return std::nullopt;
    return value;
}

std::optional<std::int64_t> readInt64(const std::filesystem::path& root, std::string_view path) {
    const auto text = readSysfs(root, path);
    if (!text)
        return std::nullopt;
    return toInt64(*text);
}

std::optional<double> batteryPowerWatts(const std::filesystem::path& root,
                                        const std::filesystem::path& battery) {
    if (const auto value = readInt64(root, (battery / "power_now").string()); value && *value >= 0)
        return static_cast<double>(*value) / 1'000'000.0;
    const auto current = readInt64(root, (battery / "current_now").string());
    const auto voltage = readInt64(root, (battery / "voltage_now").string());
    if (current && voltage && *current >= 0 && *voltage >= 0) {
        const double product = static_cast<double>(*current) * static_cast<double>(*voltage);
        return product / 1'000'000'000'000.0;
    }
    return std::nullopt;
}

std::optional<double> cpuPowerFromHelper(const GpuPaths& paths) {
    if (!sysfsExists(paths.sysfsRoot, "class/powercap"))
        return std::nullopt;
    const std::array<std::string, 2> command{paths.helperPath.string(), "cpu-power"};
    const auto captured = runCaptured(command, std::chrono::milliseconds{250});
    if (!captured || captured->status != 0)
        return std::nullopt;
    std::string_view text = captured->text;
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0)
        text.remove_suffix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0)
        text.remove_prefix(1);
    if (text.empty())
        return std::nullopt;
    double watts{};
    const auto [pointer, error] = std::from_chars(text.data(), text.data() + text.size(), watts);
    if (error != std::errc{} || pointer != text.data() + text.size() || !std::isfinite(watts))
        return std::nullopt;
    return watts;
}

std::string capacityText(const std::optional<int>& value) {
    if (!value)
        return "unknown";
    return std::format("{}%", *value);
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

std::string optionalWatts(const std::optional<double>& value) {
    return value ? std::format("{:.1f}", *value) : "null";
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

struct StatusReport {
    std::optional<std::string> online;
    std::optional<std::string> capacity;
    std::optional<std::string> state;
    std::optional<std::string> profile;
    std::optional<std::string> chargeTypes;
    std::optional<double> power;
    std::optional<double> cpuPower;
    std::string gpu;
    GpuDraw gpuDraw;
    GpuOffMethod gpuMethod{GpuOffMethod::None};
    GpuPowerState gpuPower{GpuPowerState::Unknown};
};

namespace {

std::optional<std::string> trimLine(std::string text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
        text.pop_back();
    if (text.empty())
        return std::nullopt;
    return text;
}

std::expected<StatusReport, Error> collectStatus(const std::filesystem::path& sysfsRoot,
                                                 const Config& config) {
    StatusReport report;
    GpuPaths gpuPaths = gpuPathsDefault();
    gpuPaths.sysfsRoot = sysfsRoot;
    if (const auto mains = findAcSupply(sysfsRoot))
        report.online = readOr(sysfsRoot, (*mains / "online").string());
    if (const auto battery = findPowerSupply(sysfsRoot, "Battery")) {
        report.capacity = readOr(sysfsRoot, (*battery / "capacity").string());
        report.state = readOr(sysfsRoot, (*battery / "status").string());
        report.chargeTypes = readOr(sysfsRoot, (*battery / "charge_types").string());
        report.power = batteryPowerWatts(sysfsRoot, *battery);
    }
    report.cpuPower = cpuPowerFromHelper(gpuPaths);
    const std::array<std::string, 2> command{"powerprofilesctl", "get"};
    const auto captured = runCaptured(command);
    if (captured && captured->status == 0)
        report.profile = trimLine(captured->text);
    const auto device = gpuDetect(gpuPaths);
    if (!device) {
        if (device.error() != Error::NotFound)
            return std::unexpected(device.error());
        report.gpu = "none";
        return report;
    }
    if (device->vendor == GpuVendor::None) {
        report.gpu = "none";
    } else if (device->vendor == GpuVendor::Nvidia) {
        report.gpu = std::string{gpuStateName(gpuStateOf(gpuPaths))};
    } else {
        report.gpu = device->runtimeStatus.empty() ? "unknown" : device->runtimeStatus;
    }
    if (device->vendor != GpuVendor::None)
        report.gpuDraw = gpuDrawOf(gpuPaths);
    report.gpuPower = device->power;
    if (const auto method = gpuResolveMethod(gpuPaths, config))
        report.gpuMethod = *method;
    return report;
}

std::string powerStateKey(GpuPowerState state) {
    std::string name{gpuPowerStateName(state)};
    std::ranges::transform(name, name.begin(), [](char symbol) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(symbol)));
    });
    return name;
}

void printJsonStatus(const StatusReport& report) {
    std::println("{{\"source\":\"{}\",\"capacity\":{},\"state\":{},\"profile\":{},"
                 "\"power_w\":{},\"charging\":{},\"cpu_w\":{},"
                 "\"gpu\":{{\"state\":\"{}\",\"power\":\"{}\",\"draw_w\":{},\"method\":\"{}\"}},"
                 "\"charge_types\":{},\"charge_type\":{}}}",
                 report.online ? sourceName(*report.online == "1") : "unknown",
                 report.capacity ? optionalNumber(toInt(*report.capacity)) : "null",
                 optionalString(report.state),
                 optionalString(report.profile),
                 optionalWatts(report.power),
                 report.state && *report.state == "Charging",
                 optionalWatts(report.cpuPower),
                 report.gpu,
                 powerStateKey(report.gpuPower),
                 optionalWatts(report.gpuDraw.watts),
                 gpuMethodName(report.gpuMethod),
                 optionalString(report.chargeTypes),
                 report.chargeTypes ? optionalString(activeChargeType(*report.chargeTypes))
                                    : "null");
}

std::string_view profileColor(std::string_view profile) {
    if (profile == "performance")
        return COLOR_CYAN;
    if (profile == "power-saver")
        return COLOR_GREEN;
    return COLOR_DIM;
}

void printHumanStatus(const StatusReport& report) {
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

    std::string powerText =
        report.power ? std::format("{:.1f} W", *report.power) : std::string{"unknown"};
    if (report.power && report.state && *report.state == "Charging")
        powerText += " (charging)";
    std::println("power: {}", powerText);
    if (report.cpuPower)
        std::println("  └── cpu: {}", std::format("{:.1f} W", *report.cpuPower));

    const bool gpuActive =
        report.gpu == "loaded" || report.gpu == "partial" || report.gpu == "active";
    std::println("gpu: {}",
                 gpuActive ? paintOut(std::string{markerOn()} + " " + report.gpu, COLOR_YELLOW)
                           : paintOut(std::string{markerOff()} + " " + report.gpu, COLOR_GREEN));
    if (report.gpu != "none") {
        std::println("  ├── state: {}", paintOut(gpuPowerStateName(report.gpuPower), COLOR_DIM));
        std::println("  ├── power: {}",
                     paintOut(gpuPowerText(report.gpuDraw, report.gpuPower),
                              report.gpuDraw.moduleLoaded ? COLOR_YELLOW : COLOR_GREEN));
        std::println("  └── method: {}", paintOut(gpuMethodName(report.gpuMethod), COLOR_DIM));
    }
}

}

std::expected<void, Error>
printStatus(const std::filesystem::path& sysfsRoot, const Config& config, bool json) {
    const auto report = collectStatus(sysfsRoot, config);
    if (!report) {
        logError("cannot detect the dGPU: {}", describe(report.error()));
        return std::unexpected(report.error());
    }
    if (json)
        printJsonStatus(*report);
    else
        printHumanStatus(*report);
    return {};
}

}
