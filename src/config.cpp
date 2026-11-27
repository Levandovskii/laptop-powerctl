#include "powerctl/config.hpp"

#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <string_view>

#include "powerctl/color.hpp"
#include "powerctl/log.hpp"

namespace powerctl {
namespace {

std::string_view trimView(std::string_view text) {
    constexpr std::string_view WHITESPACE{" \t\r\n"};
    const auto first = text.find_first_not_of(WHITESPACE);
    if (first == std::string_view::npos)
        return {};
    const auto last = text.find_last_not_of(WHITESPACE);
    return text.substr(first, last - first + 1);
}

std::expected<int, Error> parseInteger(std::string_view text) {
    int value{};
    const auto* begin = text.data();
    const auto* end = text.data() + text.size();
    const auto [pointer, error] = std::from_chars(begin, end, value);
    if (error != std::errc{} || pointer != end)
        return std::unexpected(Error::Invalid);
    return value;
}

std::expected<bool, Error> parseBoolean(std::string_view text) {
    if (text == "1" || text == "true" || text == "on")
        return true;
    if (text == "0" || text == "false" || text == "off")
        return false;
    return std::unexpected(Error::Invalid);
}

enum class KeyResult : std::uint8_t { Applied, Unknown, Invalid };

KeyResult applyKey(Config& config, std::string_view key, std::string_view value) {
    if (key == "AC_PROFILE") {
        config.acProfile = value;
    } else if (key == "BATTERY_PROFILE") {
        config.batteryProfile = value;
    } else if (key == "OUTPUT_NAME") {
        config.outputName = value;
    } else if (key == "AC_MODE") {
        config.acMode = value;
    } else if (key == "BATTERY_MODE") {
        config.batteryMode = value;
    } else if (key == "COLOR") {
        if (!parseColorMode(value))
            return KeyResult::Invalid;
        config.color = value;
    } else if (key == "AC_VRR") {
        const auto parsed = parseBoolean(value);
        if (!parsed)
            return KeyResult::Invalid;
        config.acVrr = *parsed;
    } else if (key == "BATTERY_VRR") {
        const auto parsed = parseBoolean(value);
        if (!parsed)
            return KeyResult::Invalid;
        config.batteryVrr = *parsed;
    } else if (key == "GPU_ECO") {
        const auto parsed = parseBoolean(value);
        if (!parsed)
            return KeyResult::Invalid;
        config.gpuEco = *parsed;
    } else if (key == "CHARGE_TARGET") {
        const auto parsed = parseInteger(value);
        if (!parsed)
            return KeyResult::Invalid;
        config.chargeTarget = *parsed;
    } else if (key == "AUDIO_POWER_SAVE") {
        const auto parsed = parseBoolean(value);
        if (!parsed)
            return KeyResult::Invalid;
        config.audioPowerSave = *parsed;
    } else if (key == "WIFI_POWER_SAVE") {
        const auto parsed = parseBoolean(value);
        if (!parsed)
            return KeyResult::Invalid;
        config.wifiPowerSave = *parsed;
    } else if (key == "USB_AUTOSUSPEND") {
        const auto parsed = parseBoolean(value);
        if (!parsed)
            return KeyResult::Invalid;
        config.usbAutosuspend = *parsed;
    } else if (key == "NOTIFY") {
        const auto parsed = parseBoolean(value);
        if (!parsed)
            return KeyResult::Invalid;
        config.notify = *parsed;
    } else if (key == "POLL_INTERVAL_MS") {
        const auto parsed = parseInteger(value);
        if (!parsed)
            return KeyResult::Invalid;
        config.pollIntervalMs = *parsed;
    } else {
        return KeyResult::Unknown;
    }
    return KeyResult::Applied;
}

}

std::vector<std::pair<std::string_view, std::string>> configValues(const Config& config) {
    return {
        {"AC_PROFILE", config.acProfile},
        {"BATTERY_PROFILE", config.batteryProfile},
        {"OUTPUT_NAME", config.outputName},
        {"AC_MODE", config.acMode},
        {"BATTERY_MODE", config.batteryMode},
        {"AC_VRR", config.acVrr ? "1" : "0"},
        {"BATTERY_VRR", config.batteryVrr ? "1" : "0"},
        {"GPU_ECO", config.gpuEco ? "1" : "0"},
        {"CHARGE_TARGET", std::to_string(config.chargeTarget)},
        {"AUDIO_POWER_SAVE", config.audioPowerSave ? "1" : "0"},
        {"WIFI_POWER_SAVE", config.wifiPowerSave ? "1" : "0"},
        {"USB_AUTOSUSPEND", config.usbAutosuspend ? "1" : "0"},
        {"NOTIFY", config.notify ? "1" : "0"},
        {"POLL_INTERVAL_MS", std::to_string(config.pollIntervalMs)},
        {"COLOR", config.color},
    };
}

std::string configOrigin(const Config& config, std::string_view key) {
    const auto found = config.origins.find(std::string{key});
    if (found == config.origins.end())
        return "default";
    return found->second;
}

std::filesystem::path systemConfigPath() { return "/etc/powerctl.conf"; }

std::filesystem::path userConfigPath() {
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg != nullptr && *xdg != '\0')
        return std::filesystem::path{xdg} / "powerctl" / "config";
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0')
        return std::filesystem::path{home} / ".config" / "powerctl" / "config";
    return {};
}

std::expected<Config, Error> loadConfig(const std::vector<std::filesystem::path>& layers) {
    Config config;
    for (const auto& layer : layers) {
        if (layer.empty())
            continue;
        std::ifstream file{layer};
        if (!file)
            continue;
        std::string line;
        while (std::getline(file, line)) {
            if (const auto comment = line.find('#'); comment != std::string::npos)
                line.erase(comment);
            const auto separator = line.find('=');
            if (separator == std::string::npos)
                continue;
            const auto key = trimView(std::string_view{line}.substr(0, separator));
            const auto value = trimView(std::string_view{line}.substr(separator + 1));
            if (key.empty())
                continue;
            const auto result = applyKey(config, key, value);
            if (result == KeyResult::Unknown) {
                logWarn("unknown config key \"{}\" in {}", key, layer.string());
                config.unknownKeys.emplace_back(key);
                continue;
            }
            if (result == KeyResult::Invalid) {
                logWarn("invalid value \"{}\" for {} in {}", value, key, layer.string());
                config.invalidKeys.emplace_back(key);
                continue;
            }
            config.origins[std::string{key}] = layer.string();
        }
    }
    if (config.pollIntervalMs < Config::MIN_POLL_INTERVAL_MS) {
        config.pollIntervalMs = Config::MIN_POLL_INTERVAL_MS;
        config.origins["POLL_INTERVAL_MS"] = "clamped";
    }
    return config;
}

}
