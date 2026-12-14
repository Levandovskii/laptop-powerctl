#pragma once

#include "laptop-powerctl/color.hpp"

#include <format>
#include <print>
#include <string>
#include <string_view>
#include <utility>

namespace laptop_powerctl {

void setVerbose(bool enabled);
bool verbose();
void setQuiet(bool enabled);
bool quiet();
void setPlanToStderr(bool enabled);
bool planToStderr();
void setProgramName(std::string_view name);
std::string_view programName();

template <typename... Args> void printPlan(std::format_string<Args...> message, Args&&... args) {
    const std::string text = std::format(message, std::forward<Args>(args)...);
    if (planToStderr())
        std::println(stderr, "{}", text);
    else
        std::println("{}", text);
}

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
    if (quiet())
        return;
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
