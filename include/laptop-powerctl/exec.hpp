#pragma once

#include <chrono>
#include <expected>
#include <span>
#include <string>
#include <string_view>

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

std::expected<CommandOutput, Error> runCaptured(std::span<const std::string> args);
std::expected<CommandOutput, Error> runCaptured(std::span<const std::string> args,
                                                std::chrono::milliseconds timeout);
bool commandExists(std::string_view name);

}
