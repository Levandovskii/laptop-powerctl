#pragma once

#include <format>
#include <print>
#include <string>
#include <utility>

namespace powerctl {

void setVerbose(bool enabled);
bool verbose();

template <typename... Args> void logInfo(std::format_string<Args...> message, Args&&... args) {
    if (!verbose())
        return;
    std::println(stderr, "powerctl: info: {}", std::format(message, std::forward<Args>(args)...));
}

template <typename... Args> void logWarn(std::format_string<Args...> message, Args&&... args) {
    std::println(stderr, "powerctl: warn: {}", std::format(message, std::forward<Args>(args)...));
}

template <typename... Args> void logError(std::format_string<Args...> message, Args&&... args) {
    std::println(stderr, "powerctl: error: {}", std::format(message, std::forward<Args>(args)...));
}

} // namespace powerctl
