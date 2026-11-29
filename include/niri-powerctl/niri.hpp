#pragma once

#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "niri-powerctl/error.hpp"

namespace niri_powerctl {

struct OutputState {
    std::string name;
    std::string modeLine;
    std::string mode;
    std::optional<double> refreshHz;
    bool vrrSupported{false};
    bool vrrEnabled{false};
    std::vector<std::string> modes;
};

struct DisplayDefaults {
    std::string output;
    std::string acMode;
    std::string batteryMode;
};

OutputState parseOutputs(std::string_view text, std::string_view outputName = {});
std::optional<DisplayDefaults> displayDefaults(const OutputState& state);
std::expected<OutputState, Error> currentOutput(std::string_view outputName = {});

}
