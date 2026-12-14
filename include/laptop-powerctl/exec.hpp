#pragma once

#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <utility>
#include <vector>

#include "laptop-powerctl/error.hpp"

namespace laptop_powerctl {

constexpr std::chrono::milliseconds DEFAULT_TIMEOUT{5000};

using CommandStarted = void (*)(pid_t pid, bool ownGroup);
using CommandFinished = void (*)(pid_t pid, bool ownGroup);

int runCommand(std::span<const std::string> args, std::chrono::milliseconds timeout);
int runCommandInherit(std::span<const std::string> args, std::chrono::milliseconds timeout);
std::expected<int, Error>
runCommandStatus(std::span<const std::string> args,
                 std::chrono::milliseconds timeout = std::chrono::milliseconds{0},
                 CommandStarted onStarted = nullptr,
                 CommandFinished onFinished = nullptr);
struct CommandOutput {
    int status{0};
    bool truncated{false};
    std::string text;
};

struct SpawnOptions {
    std::filesystem::path workingDirectory;
    std::vector<std::pair<std::string, std::string>> environment;
    bool ownProcessGroup{false};
    std::size_t maxOutputBytes{0};
};

std::expected<CommandOutput, Error> runCaptured(std::span<const std::string> args);
std::expected<CommandOutput, Error> runCaptured(std::span<const std::string> args,
                                                std::chrono::milliseconds timeout);
std::expected<CommandOutput, Error> runCaptured(std::span<const std::string> args,
                                                std::chrono::milliseconds timeout,
                                                const SpawnOptions& options);
bool commandExists(std::string_view name);

}
