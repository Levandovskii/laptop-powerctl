#pragma once

#include "niri-powerctl/color.hpp"

#include <format>
#include <print>
#include <string>
#include <utility>

namespace niri_powerctl {

void setVerbose(bool enabled);
bool verbose();

template <typename... Args> void logInfo(std::format_string<Args...> message, Args&&... args) {
    if (!verbose())
        return;
    std::println(stderr,
                 "{}",
                 paintErr(std::format("niri-powerctl: info: {}",
                                      std::format(message, std::forward<Args>(args)...)),
                          COLOR_DIM));
}

template <typename... Args> void logWarn(std::format_string<Args...> message, Args&&... args) {
    std::println(stderr,
                 "{}",
                 paintErr(std::format("niri-powerctl: warn: {}",
                                      std::format(message, std::forward<Args>(args)...)),
                          COLOR_YELLOW));
}

template <typename... Args> void logError(std::format_string<Args...> message, Args&&... args) {
    std::println(stderr,
                 "{}",
                 paintErr(std::format("niri-powerctl: error: {}",
                                      std::format(message, std::forward<Args>(args)...)),
                          COLOR_RED));
}

}
