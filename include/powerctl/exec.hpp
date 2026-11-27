#pragma once

#include <chrono>
#include <expected>
#include <span>
#include <string>
#include <string_view>

#include "powerctl/error.hpp"

namespace powerctl {

constexpr std::chrono::milliseconds DEFAULT_TIMEOUT{5000};

int runCommand(std::span<const std::string> args, std::chrono::milliseconds timeout);
int runCommandInherit(std::span<const std::string> args, std::chrono::milliseconds timeout);
std::expected<int, Error> runCommandStatus(std::span<const std::string> args,
                                           std::chrono::milliseconds timeout);
std::expected<std::string, Error> captureOutput(std::string_view shellCommand);
std::expected<std::string, Error> captureLine(std::string_view shellCommand);
bool commandExists(std::string_view name);

} // namespace powerctl
