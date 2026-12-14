#pragma once

#include <expected>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "laptop-powerctl/error.hpp"

namespace laptop_powerctl {

struct Config {
    static constexpr int MIN_POLL_INTERVAL_MS{200};
    static constexpr int MIN_HOOK_TIMEOUT_S{1};
    static constexpr int MAX_HOOK_TIMEOUT_S{600};

    std::string acProfile{"balanced"};
    std::string batteryProfile{"power-saver"};
    std::string acGpu{"keep"};
    std::string batteryGpu{"keep"};
    std::string acBrightness{"keep"};
    std::string batteryBrightness{"keep"};
    std::string backlight;
    std::string chargeLimit{"keep"};
    std::string conservationMode{"auto"};
    std::string gpuOffMethod{"auto"};
    bool audioPowerSave{true};
    bool wifiPowerSave{false};
    bool usbAutosuspend{false};
    bool notify{true};
    int pollIntervalMs{2000};
    int hookTimeout{10};
    std::string color{"auto"};
    std::string trickleCharge{"auto"};
    std::map<std::string, std::string> origins;
    std::vector<std::string> unknownKeys;
    std::vector<std::string> invalidKeys;
};

std::expected<Config, Error> loadConfig(const std::vector<std::filesystem::path>& layers);
std::vector<std::pair<std::string_view, std::string>> configValues(const Config& config);
std::string configOrigin(const Config& config, std::string_view key);
std::filesystem::path systemConfigPath();
std::filesystem::path userConfigPath();

}
