#pragma once

#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>
#include <sys/types.h>

namespace laptop_powerctl {

struct HookResult {
    int status{0};
    bool timedOut{false};
    std::string output;
};

constexpr std::size_t HOOK_OUTPUT_LIMIT{4096};
constexpr std::string_view HOOK_TRUNCATED_MARKER{"... (truncated)"};

HookResult runHook(std::string_view command, std::chrono::milliseconds timeout);
bool hookRunsAsUser(uid_t effectiveUid);
std::string capHookOutput(std::string_view output, std::size_t limit = HOOK_OUTPUT_LIMIT);
void printHookOutput(std::string_view output);

}
