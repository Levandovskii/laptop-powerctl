#include <algorithm>
#include <array>
#include <cstdio>
#include <format>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

#include "laptop-powerctl/cli.hpp"
#include "laptop-powerctl/cli_parse.hpp"
#include "laptop-powerctl/config.hpp"
#include "laptop-powerctl/gpu.hpp"
#include "laptop-powerctl/log.hpp"
#include "laptop-powerctl/status.hpp"
#include "laptop-powerctl/version.hpp"

namespace {

using laptop_powerctl::cli::Globals;

std::optional<std::string_view> suggestCommand(std::string_view name) {
    static constexpr std::array<std::string_view, 10> COMMANDS{
        "status",
        "policy",
        "gpu",
        "charge",
        "hook",
        "watch",
        "config",
        "version",
        "completion",
        "help",
    };
    auto distance = [](std::string_view left, std::string_view right) {
        std::vector<std::size_t> previous(right.size() + 1);
        std::vector<std::size_t> current(right.size() + 1);
        for (std::size_t index = 0; index <= right.size(); ++index)
            previous[index] = index;
        for (std::size_t row = 1; row <= left.size(); ++row) {
            current[0] = row;
            for (std::size_t column = 1; column <= right.size(); ++column) {
                const std::size_t cost = left[row - 1] == right[column - 1] ? 0 : 1;
                current[column] = std::min({
                    previous[column] + 1,
                    current[column - 1] + 1,
                    previous[column - 1] + cost,
                });
            }
            previous = current;
        }
        return previous[right.size()];
    };
    std::optional<std::string_view> best;
    std::size_t bestDistance{3};
    for (const auto candidate : COMMANDS) {
        const auto value = distance(name, candidate);
        if (value < bestDistance) {
            bestDistance = value;
            best = candidate;
        }
    }
    return best;
}

int statusCommand(const Globals& globals,
                  const laptop_powerctl::Config& config,
                  std::span<const std::string_view> arguments,
                  std::string_view program) {
    bool json{false};
    for (const auto& current : arguments) {
        if (current == "--json") {
            json = true;
        } else {
            std::println(stderr, "laptop-powerctl: error: unknown argument \"{}\"", current);
            std::println(stderr, "usage: {} status [--json]", program);
            return 2;
        }
    }
    const auto result = laptop_powerctl::printStatus(globals.sysfsRoot, config, json);
    return result ? 0 : 1;
}

int helpCommand(std::span<const std::string_view> arguments, std::string_view program) {
    if (arguments.empty()) {
        laptop_powerctl::cli::printUsage(stdout, program);
        return 0;
    }
    if (arguments.size() > 1) {
        std::println(stderr, "laptop-powerctl: error: unknown argument \"{}\"", arguments[1]);
        std::println(stderr, "usage: {} help [command]", program);
        return 2;
    }
    if (laptop_powerctl::cli::findCommand(arguments.front()) != nullptr) {
        laptop_powerctl::cli::printCommandHelp(stdout, arguments.front());
        return 0;
    }
    std::println(stderr, "laptop-powerctl: error: unknown command \"{}\"", arguments.front());
    laptop_powerctl::cli::printShortUsage(stderr, program);
    return 2;
}

int gpuRunAlias(const Globals& globals,
                const laptop_powerctl::Config& config,
                std::span<const std::string_view> arguments) {
    std::vector<std::string> child;
    child.reserve(arguments.size());
    for (const auto& argument : arguments)
        child.emplace_back(argument);
    laptop_powerctl::GpuPaths paths = laptop_powerctl::gpuPathsDefault();
    paths.sysfsRoot = globals.sysfsRoot;
    const auto result = laptop_powerctl::gpuRun(paths, config, child);
    if (!result)
        return laptop_powerctl::cli::reportError(result.error(), "gpu-run failed");
    return *result;
}

bool wantsHelp(std::span<const std::string_view> arguments) {
    return std::ranges::any_of(arguments, [](std::string_view argument) {
        return argument == "-h" || argument == "--help";
    });
}

}

namespace laptop_powerctl::cli {

int dispatch(const Invocation& invocation, std::string_view program) {
    using namespace laptop_powerctl::cli;
    const auto& arguments = invocation.arguments;
    if (!invocation.passThrough && wantsHelp(arguments)) {
        if (findCommand(invocation.command) != nullptr)
            printCommandHelp(stdout, invocation.command);
        else
            printUsage(stdout, program);
        return 0;
    }
    if (invocation.command == "help")
        return helpCommand(arguments, program);
    if (invocation.command == "version") {
        if (!arguments.empty()) {
            std::println(
                stderr, "laptop-powerctl: error: unknown argument \"{}\"", arguments.front());
            std::println(stderr, "usage: {} version", program);
            return 2;
        }
        std::println("laptop-powerctl {}", LAPTOP_POWERCTL_VERSION);
        return 0;
    }

    for (const auto& layer : invocation.globals.explicitLayers) {
        std::error_code error;
        if (layer.empty() || !std::filesystem::is_regular_file(layer, error) ||
            ::access(layer.c_str(), R_OK) != 0)
            return reportError(
                laptop_powerctl::Error::NotFound,
                std::format("cannot read the configuration layer \"{}\"", layer.string()));
    }
    const auto config = laptop_powerctl::loadConfig(invocation.globals.layers);
    if (!config)
        return reportError(config.error(), "cannot read the configuration");
    const auto colorMode = invocation.color.value_or(
        laptop_powerctl::parseColorMode(config->color).value_or(laptop_powerctl::ColorMode::Auto));
    laptop_powerctl::initColor(colorMode, isatty(STDOUT_FILENO) != 0, isatty(STDERR_FILENO) != 0);

    if (invocation.command == "status")
        return statusCommand(invocation.globals, *config, arguments, program);
    if (invocation.command == "policy")
        return commandPolicy(invocation.globals, *config, arguments, program);
    if (invocation.command == "config")
        return commandConfig(*config, arguments, program);
    if (invocation.command == "hook")
        return commandHook(*config, arguments, program);
    if (invocation.command == "completion")
        return commandCompletion(arguments, program);
    if (invocation.command == "gpu")
        return commandGpu(invocation.globals, *config, arguments, program);
    if (invocation.command == "charge")
        return commandCharge(invocation.globals, *config, arguments, program);
    if (invocation.command == "gpu-run")
        return gpuRunAlias(invocation.globals, *config, arguments);
    if (invocation.command == "watch")
        return commandWatch(invocation.globals, *config, arguments, program);

    std::println(stderr, "laptop-powerctl: error: unknown command \"{}\"", invocation.command);
    if (const auto suggestion = suggestCommand(invocation.command))
        std::println(stderr, "Did you mean \"{}\"?", *suggestion);
    printShortUsage(stderr, program);
    printHint(stderr, program);
    return 2;
}

}
