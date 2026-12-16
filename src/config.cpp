#include "laptop-powerctl/config.hpp"

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <string_view>

#include "laptop-powerctl/brightness.hpp"
#include "laptop-powerctl/color.hpp"
#include "laptop-powerctl/log.hpp"
#include "laptop-powerctl/paths.hpp"
#include "laptop-powerctl/sysfs.hpp"
#include "laptop-powerctl/version.hpp"

namespace laptop_powerctl {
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
    const auto value = parseInt(text);
    if (!value)
        return std::unexpected(Error::Invalid);
    return *value;
}

std::expected<bool, Error> parseBoolean(std::string_view text) {
    if (text == "1" || text == "true" || text == "on")
        return true;
    if (text == "0" || text == "false" || text == "off")
        return false;
    return std::unexpected(Error::Invalid);
}

enum class KeyResult : std::uint8_t { Applied, Unknown, Invalid };

bool validProfile(std::string_view value) {
    return value == "performance" || value == "balanced" || value == "power-saver";
}

bool validPercentOrKeep(std::string_view value) {
    if (value == "keep")
        return true;
    const auto parsed = parseInteger(value);
    return parsed && *parsed >= 1 && *parsed <= 100;
}

bool validGpuSetting(std::string_view value) {
    return value == "on" || value == "off" || value == "keep";
}

bool validGpuOffMethod(std::string_view value) {
    return value == "auto" || value == "runtime-pm" || value == "acpi" || value == "none";
}

bool validTrickleCharge(std::string_view value) {
    return value == "auto" || value == "on" || value == "off";
}

bool validConservationMode(std::string_view value) {
    return value == "auto" || value == "on" || value == "off";
}

template <typename Validator>
KeyResult assignString(std::string& target, std::string_view value, Validator valid) {
    if (!valid(value))
        return KeyResult::Invalid;
    target = value;
    return KeyResult::Applied;
}

KeyResult applyStringKey(Config& config, std::string_view key, std::string_view value) {
    if (key == "AC_PROFILE")
        return assignString(config.acProfile, value, validProfile);
    if (key == "BATTERY_PROFILE")
        return assignString(config.batteryProfile, value, validProfile);
    if (key == "COLOR")
        return assignString(config.color, value, [](std::string_view text) {
            return parseColorMode(text).has_value();
        });
    if (key == "AC_GPU")
        return assignString(config.acGpu, value, validGpuSetting);
    if (key == "BATTERY_GPU")
        return assignString(config.batteryGpu, value, validGpuSetting);
    if (key == "GPU_OFF_METHOD")
        return assignString(config.gpuOffMethod, value, validGpuOffMethod);
    if (key == "TRICKLE_CHARGE")
        return assignString(config.trickleCharge, value, validTrickleCharge);
    if (key == "AC_BRIGHTNESS")
        return assignString(config.acBrightness, value, validPercentOrKeep);
    if (key == "BATTERY_BRIGHTNESS")
        return assignString(config.batteryBrightness, value, validPercentOrKeep);
    if (key == "BACKLIGHT")
        return assignString(config.backlight, value, [](std::string_view text) {
            return text.empty() || backlightNameValid(text);
        });
    if (key == "CHARGE_LIMIT")
        return assignString(config.chargeLimit, value, validPercentOrKeep);
    if (key == "CONSERVATION_MODE")
        return assignString(config.conservationMode, value, validConservationMode);
    return KeyResult::Unknown;
}

KeyResult applyFlagKey(Config& config, std::string_view key, std::string_view value) {
    bool* target = nullptr;
    if (key == "AUDIO_POWER_SAVE")
        target = &config.audioPowerSave;
    else if (key == "WIFI_POWER_SAVE")
        target = &config.wifiPowerSave;
    else if (key == "USB_AUTOSUSPEND")
        target = &config.usbAutosuspend;
    else if (key == "NOTIFY")
        target = &config.notify;
    else
        return KeyResult::Unknown;
    const auto parsed = parseBoolean(value);
    if (!parsed)
        return KeyResult::Invalid;
    *target = *parsed;
    return KeyResult::Applied;
}

KeyResult applyIntKey(Config& config, std::string_view key, std::string_view value) {
    int* target = nullptr;
    if (key == "POLL_INTERVAL_MS")
        target = &config.pollIntervalMs;
    else if (key == "HOOK_TIMEOUT")
        target = &config.hookTimeout;
    else
        return KeyResult::Unknown;
    const auto parsed = parseInteger(value);
    if (!parsed)
        return KeyResult::Invalid;
    *target = *parsed;
    return KeyResult::Applied;
}

KeyResult applyKey(Config& config, std::string_view key, std::string_view value) {
    if (const auto result = applyStringKey(config, key, value); result != KeyResult::Unknown)
        return result;
    if (const auto result = applyFlagKey(config, key, value); result != KeyResult::Unknown)
        return result;
    return applyIntKey(config, key, value);
}

}

std::vector<std::pair<std::string_view, std::string>> configValues(const Config& config) {
    return {
        {"AC_PROFILE", config.acProfile},
        {"BATTERY_PROFILE", config.batteryProfile},
        {"HOOK_TIMEOUT", std::to_string(config.hookTimeout)},
        {"AC_GPU", config.acGpu},
        {"BATTERY_GPU", config.batteryGpu},
        {"GPU_OFF_METHOD", config.gpuOffMethod},
        {"AUDIO_POWER_SAVE", config.audioPowerSave ? "1" : "0"},
        {"WIFI_POWER_SAVE", config.wifiPowerSave ? "1" : "0"},
        {"USB_AUTOSUSPEND", config.usbAutosuspend ? "1" : "0"},
        {"NOTIFY", config.notify ? "1" : "0"},
        {"POLL_INTERVAL_MS", std::to_string(config.pollIntervalMs)},
        {"COLOR", config.color},
        {"TRICKLE_CHARGE", config.trickleCharge},
        {"AC_BRIGHTNESS", config.acBrightness},
        {"BATTERY_BRIGHTNESS", config.batteryBrightness},
        {"BACKLIGHT", config.backlight},
        {"CHARGE_LIMIT", config.chargeLimit},
        {"CONSERVATION_MODE", config.conservationMode},
    };
}

std::string configOrigin(const Config& config, std::string_view key) {
    const auto found = config.origins.find(std::string{key});
    if (found == config.origins.end())
        return "default";
    return found->second;
}

std::filesystem::path systemConfigPath() {
    if (const char* override = std::getenv("LAPTOP_POWERCTL_SYSTEM_CONFIG");
        override != nullptr && *override != '\0')
        return override;
    return std::filesystem::path{LAPTOP_POWERCTL_SYSCONFDIR} / "laptop-powerctl.conf";
}

std::filesystem::path userConfigPath() {
    const auto configHome = configHomeDirectory();
    if (configHome.empty())
        return {};
    return configHome / "laptop-powerctl" / "config";
}

void applyConfigLine(Config& config, const std::filesystem::path& layer, std::string_view trimmed) {
    if (trimmed.empty() || trimmed.starts_with('#'))
        return;
    const auto separator = trimmed.find('=');
    if (separator == std::string_view::npos) {
        logWarn("malformed config line \"{}\" in {}", trimmed, layer.string());
        config.invalidKeys.emplace_back(trimmed);
        return;
    }
    const auto key = trimView(trimmed.substr(0, separator));
    const auto value = trimView(trimmed.substr(separator + 1));
    if (key.empty()) {
        logWarn("malformed config line \"{}\" in {}", trimmed, layer.string());
        config.invalidKeys.emplace_back(trimmed);
        return;
    }
    const auto result = applyKey(config, key, value);
    if (result == KeyResult::Unknown) {
        logWarn("unknown config key \"{}\" in {}", key, layer.string());
        config.unknownKeys.emplace_back(key);
        return;
    }
    if (result == KeyResult::Invalid) {
        logWarn("invalid value \"{}\" for {} in {}", value, key, layer.string());
        config.invalidKeys.emplace_back(key);
        return;
    }
    config.origins[std::string{key}] = layer.string();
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
        while (std::getline(file, line))
            applyConfigLine(config, layer, trimView(line));
    }
    if (config.pollIntervalMs < Config::MIN_POLL_INTERVAL_MS) {
        config.pollIntervalMs = Config::MIN_POLL_INTERVAL_MS;
        config.origins["POLL_INTERVAL_MS"] = "clamped";
    }
    if (config.hookTimeout < Config::MIN_HOOK_TIMEOUT_S) {
        config.hookTimeout = Config::MIN_HOOK_TIMEOUT_S;
        config.origins["HOOK_TIMEOUT"] = "clamped";
    } else if (config.hookTimeout > Config::MAX_HOOK_TIMEOUT_S) {
        config.hookTimeout = Config::MAX_HOOK_TIMEOUT_S;
        config.origins["HOOK_TIMEOUT"] = "clamped";
    }
    return config;
}

}
