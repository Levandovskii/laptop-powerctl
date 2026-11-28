#pragma once

#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "npowerctl/error.hpp"

namespace npowerctl {

struct OutputState {
    std::string name;
    std::string modeLine;
    std::string mode;
    std::optional<double> refreshHz;
    bool vrrSupported{false};
    bool vrrEnabled{false};
    std::vector<std::string> modes;
};

OutputState parseOutputs(std::string_view text, std::string_view outputName = {});
std::expected<OutputState, Error> currentOutput(std::string_view outputName = {});

} // namespace npowerctl
