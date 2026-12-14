#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <utility>
#include <vector>

#include "laptop-powerctl/config.hpp"

namespace laptop_powerctl {

enum class HookState : std::uint8_t { Ok, NotExecutable, Skipped };

struct HookEntry {
    std::string name;
    std::filesystem::path path;
    HookState state{HookState::Ok};
};

struct HookResult {
    int status{0};
    bool timedOut{false};
    bool spawnFailed{false};
    std::string output;
};

struct HookReport {
    std::size_t total{0};
    bool executed{false};
    bool failed{false};
};

constexpr std::size_t HOOK_OUTPUT_LIMIT{4096};
constexpr std::string_view HOOK_TRUNCATED_MARKER{"... (truncated)"};

std::filesystem::path hooksDirectory();
std::vector<HookEntry> listHooks(const std::filesystem::path& directory);
HookResult runHookFile(const std::filesystem::path& path,
                       std::chrono::milliseconds timeout,
                       const std::vector<std::pair<std::string, std::string>>& environment);
HookReport runHooks(const Config& config, std::string_view event, bool dryRun, uid_t effectiveUid);
std::string_view hookStateName(HookState state);
bool hookRunsAsUser(uid_t effectiveUid);
std::string capHookOutput(std::string_view output, std::size_t limit = HOOK_OUTPUT_LIMIT);
void printHookOutput(std::string_view name, std::string_view output);

}
