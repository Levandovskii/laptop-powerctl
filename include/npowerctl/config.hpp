#pragma once

#include <expected>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "npowerctl/error.hpp"

namespace npowerctl {

struct Config {
    static constexpr int MIN_POLL_INTERVAL_MS{200};

    std::string acProfile{"balanced"};
    std::string batteryProfile{"power-saver"};
    std::string outputName{"eDP-1"};
    std::string acMode{"2560x1600@165.019"};
    std::string batteryMode{"2560x1600@60.008"};
    bool acVrr{true};
    bool batteryVrr{false};
    bool gpuEco{true};
    int chargeTarget{0};
    bool audioPowerSave{true};
    bool wifiPowerSave{false};
    bool usbAutosuspend{false};
    bool notify{true};
    int pollIntervalMs{2000};
    std::string color{"auto"};
    std::map<std::string, std::string> origins;
    std::vector<std::string> unknownKeys;
    std::vector<std::string> invalidKeys;
};

std::expected<Config, Error> loadConfig(const std::vector<std::filesystem::path>& layers);
std::vector<std::pair<std::string_view, std::string>> configValues(const Config& config);
std::string configOrigin(const Config& config, std::string_view key);
std::filesystem::path systemConfigPath();
std::filesystem::path userConfigPath();

} // namespace npowerctl
