#pragma once

#include <cstdio>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "laptop-powerctl/config.hpp"
#include "laptop-powerctl/error.hpp"

namespace laptop_powerctl::cli {

struct Globals {
    std::filesystem::path sysfsRoot{"/sys"};
    std::vector<std::filesystem::path> layers;
    std::vector<std::filesystem::path> explicitLayers;
    bool verbose{false};
    bool quiet{false};
};

struct CommandHelp {
    std::string_view name;
    std::string_view synopsis;
    std::string_view description;
    std::vector<std::string_view> examples;
};

const std::vector<CommandHelp>& commandTable();
const CommandHelp* findCommand(std::string_view name);
void printWrapped(std::FILE* stream, std::string_view text, std::size_t width);
void printCommandHelp(std::FILE* stream, std::string_view command);
void printUsage(std::FILE* stream, std::string_view program);
void printShortUsage(std::FILE* stream, std::string_view program);
void printHint(std::FILE* stream, std::string_view program);

int exitCodeFor(Error error);
int reportError(Error error, std::string_view message);
std::string gpuStateJson(const std::filesystem::path& sysfsRoot, const Config& config);

int commandPolicy(const Globals& globals,
                  const Config& config,
                  std::span<const std::string_view> arguments,
                  std::string_view program);
int commandGpu(const Globals& globals,
               const Config& config,
               std::span<const std::string_view> arguments,
               std::string_view program);
int commandCharge(const Globals& globals,
                  const Config& config,
                  std::span<const std::string_view> arguments,
                  std::string_view program);
int commandConfig(const Config& config,
                  std::span<const std::string_view> arguments,
                  std::string_view program);
int commandHook(const Config& config,
                std::span<const std::string_view> arguments,
                std::string_view program);
int commandCompletion(std::span<const std::string_view> arguments, std::string_view program);
int commandWatch(const Globals& globals,
                 const Config& config,
                 std::span<const std::string_view> arguments,
                 std::string_view program);

}
