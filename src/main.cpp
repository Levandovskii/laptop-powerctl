#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

#include "laptop-powerctl/cli.hpp"
#include "laptop-powerctl/color.hpp"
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
        "brightness",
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

struct Invocation {
    Globals globals;
    std::optional<laptop_powerctl::ColorMode> color;
    std::string_view command;
    std::vector<std::string_view> arguments;
    bool passThrough{false};
};

struct ParseResult {
    int earlyCode{-1};
};

int parseColorOption(std::string_view value, std::optional<laptop_powerctl::ColorMode>& color) {
    const auto mode = laptop_powerctl::parseColorMode(value);
    if (!mode) {
        std::println(stderr, "laptop-powerctl: error: --color expects auto, always or never");
        return 2;
    }
    color = *mode;
    return 0;
}

ParseResult parseInvocation(int argc, char** argv, Invocation& invocation) {
    invocation.globals.layers = {
        laptop_powerctl::systemConfigPath(),
        laptop_powerctl::userConfigPath(),
    };
    invocation.arguments.reserve(static_cast<std::size_t>(argc));
    ParseResult result;
    bool haveCommand{false};
    int index = 1;
    while (index < argc) {
        const std::string_view current{argv[index]};
        if (haveCommand && current == "--") {
            ++index;
            while (index < argc)
                invocation.arguments.emplace_back(argv[index++]);
            break;
        }
        if (!haveCommand && !current.starts_with('-')) {
            invocation.command = current;
            haveCommand = true;
            ++index;
        } else if (current == "--root" && index + 1 < argc) {
            invocation.globals.sysfsRoot = argv[index + 1];
            index += 2;
        } else if (current == "--config" && index + 1 < argc) {
            invocation.globals.layers.emplace_back(argv[index + 1]);
            index += 2;
        } else if (current.starts_with("--color=")) {
            if (parseColorOption(current.substr(8), invocation.color) != 0) {
                result.earlyCode = 2;
                return result;
            }
            ++index;
        } else if (current == "--color" && index + 1 < argc) {
            if (parseColorOption(argv[index + 1], invocation.color) != 0) {
                result.earlyCode = 2;
                return result;
            }
            index += 2;
        } else if (current == "--verbose" || current == "-v") {
            invocation.globals.verbose = true;
            laptop_powerctl::setVerbose(true);
            ++index;
        } else if (current == "--quiet" || current == "-q") {
            invocation.globals.quiet = true;
            laptop_powerctl::setQuiet(true);
            ++index;
        } else if (!haveCommand && current == "--version") {
            std::println("laptop-powerctl {}", LAPTOP_POWERCTL_VERSION);
            result.earlyCode = 0;
            return result;
        } else if (!haveCommand && (current == "-h" || current == "--help")) {
            laptop_powerctl::cli::printUsage(stdout, argv[0]);
            result.earlyCode = 0;
            return result;
        } else if (!haveCommand && current.starts_with('-')) {
            std::println(stderr, "laptop-powerctl: error: unknown option \"{}\"", current);
            laptop_powerctl::cli::printShortUsage(stderr, argv[0]);
            laptop_powerctl::cli::printHint(stderr, argv[0]);
            result.earlyCode = 2;
            return result;
        } else {
            invocation.arguments.emplace_back(current);
            ++index;
        }
    }
    if (!haveCommand) {
        laptop_powerctl::cli::printShortUsage(stderr, argv[0]);
        laptop_powerctl::cli::printHint(stderr, argv[0]);
        result.earlyCode = 2;
        return result;
    }
    invocation.passThrough = invocation.command == "gpu-run" ||
                             (invocation.command == "gpu" && !invocation.arguments.empty() &&
                              invocation.arguments.front() == "run");
    return result;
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
        std::println("laptop-powerctl {}", LAPTOP_POWERCTL_VERSION);
        return 0;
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
    if (invocation.command == "brightness")
        return commandBrightness(invocation.globals, *config, arguments, program);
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

int run(int argc, char** argv) {
    laptop_powerctl::setProgramName(std::filesystem::path{argv[0]}.filename().string());
    Invocation invocation;
    const auto parsed = parseInvocation(argc, argv, invocation);
    if (parsed.earlyCode >= 0)
        return parsed.earlyCode;
    return dispatch(invocation, argv[0]);
}

}

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& error) {
        const std::string message = std::string{"laptop-powerctl: error: "} + error.what() + "\n";
        std::fwrite(message.data(), 1, message.size(), stderr);
        return 1;
    } catch (...) {
        constexpr std::string_view message{"laptop-powerctl: error: unexpected failure\n"};
        std::fwrite(message.data(), 1, message.size(), stderr);
        return 1;
    }
}
