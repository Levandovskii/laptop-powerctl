#pragma once

#include "laptop-powerctl/color.hpp"

#include <format>
#include <print>
#include <string>
#include <utility>

namespace laptop_powerctl {

void setVerbose(bool enabled);
bool verbose();

template <typename... Args> void logInfo(std::format_string<Args...> message, Args&&... args) {
    if (!verbose())
        return;
    std::println(stderr,
                 "{}",
                 paintErr(std::format("laptop-powerctl: info: {}",
                                      std::format(message, std::forward<Args>(args)...)),
                          COLOR_DIM));
}

template <typename... Args> void logWarn(std::format_string<Args...> message, Args&&... args) {
    std::println(stderr,
                 "{}",
                 paintErr(std::format("laptop-powerctl: warn: {}",
                                      std::format(message, std::forward<Args>(args)...)),
                          COLOR_YELLOW));
}

template <typename... Args> void logError(std::format_string<Args...> message, Args&&... args) {
    std::println(stderr,
                 "{}",
                 paintErr(std::format("laptop-powerctl: error: {}",
                                      std::format(message, std::forward<Args>(args)...)),
                          COLOR_RED));
}

}
