#pragma once

#include <chrono>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "laptop-powerctl/error.hpp"

namespace laptop_powerctl {

constexpr std::chrono::milliseconds DEFAULT_TIMEOUT{5000};

int runCommand(std::span<const std::string> args, std::chrono::milliseconds timeout);
int runCommandInherit(std::span<const std::string> args, std::chrono::milliseconds timeout);
std::expected<int, Error>
runCommandStatus(std::span<const std::string> args,
                 std::chrono::milliseconds timeout = std::chrono::milliseconds{0});
struct CommandOutput {
    int status{0};
    std::string text;
};

struct SpawnOptions {
    std::filesystem::path workingDirectory;
    std::vector<std::pair<std::string, std::string>> environment;
    bool ownProcessGroup{false};
};

std::expected<CommandOutput, Error> runCaptured(std::span<const std::string> args);
std::expected<CommandOutput, Error> runCaptured(std::span<const std::string> args,
                                                std::chrono::milliseconds timeout);
std::expected<CommandOutput, Error> runCaptured(std::span<const std::string> args,
                                                std::chrono::milliseconds timeout,
                                                const SpawnOptions& options);
bool commandExists(std::string_view name);

}
