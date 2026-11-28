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

#include "npowerctl/cli.hpp"
#include "npowerctl/color.hpp"
#include "npowerctl/config.hpp"
#include "npowerctl/gpu.hpp"
#include "npowerctl/log.hpp"
#include "npowerctl/status.hpp"
#include "npowerctl/version.hpp"

namespace {

using npowerctl::cli::Globals;

std::optional<std::string_view> suggestCommand(std::string_view name) {
    static constexpr std::array<std::string_view, 10> COMMANDS{
        "status",
        "policy",
        "display",
        "session",
        "gpu",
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
    std::optional<npowerctl::ColorMode> color;
    std::string_view command;
    std::vector<std::string_view> arguments;
    bool passThrough{false};
};

struct ParseResult {
    int nextIndex{1};
    int earlyCode{-1};
};

int parseColorOption(std::string_view value, std::optional<npowerctl::ColorMode>& color) {
    const auto mode = npowerctl::parseColorMode(value);
    if (!mode) {
        std::println(stderr, "npowerctl: error: --color expects auto, always or never");
        return 2;
    }
    color = *mode;
    return 0;
}

ParseResult parseGlobalOptions(int argc, char** argv, Invocation& invocation) {
    invocation.globals.layers = {npowerctl::systemConfigPath(), npowerctl::userConfigPath()};
    ParseResult result;
    int index = 1;
    while (index < argc) {
        const std::string_view current{argv[index]};
        if (current == "--root" && index + 1 < argc) {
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
        } else if (current == "--verbose") {
            invocation.globals.verbose = true;
            npowerctl::setVerbose(true);
            ++index;
        } else if (current == "-h" || current == "--help") {
            npowerctl::cli::printUsage(stdout, argv[0]);
            result.earlyCode = 0;
            return result;
        } else if (current.starts_with('-')) {
            std::println(stderr, "npowerctl: error: unknown option \"{}\"", current);
            npowerctl::cli::printShortUsage(stderr, argv[0]);
            npowerctl::cli::printHint(stderr, argv[0]);
            result.earlyCode = 2;
            return result;
        } else {
            break;
        }
    }
    result.nextIndex = index;
    return result;
}

int parseCommandLine(int argc, char** argv, int startIndex, Invocation& invocation) {
    if (startIndex >= argc) {
        npowerctl::cli::printShortUsage(stderr, argv[0]);
        npowerctl::cli::printHint(stderr, argv[0]);
        return 2;
    }
    int index = startIndex;
    invocation.command = argv[index++];
    invocation.passThrough =
        invocation.command == "gpu-run" ||
        (invocation.command == "gpu" && index < argc && std::string_view{argv[index]} == "run");
    invocation.arguments.reserve(static_cast<std::size_t>(argc));
    while (index < argc) {
        const std::string_view current{argv[index++]};
        if (current == "--verbose") {
            npowerctl::setVerbose(true);
        } else if (current.starts_with("--color=")) {
            if (parseColorOption(current.substr(8), invocation.color) != 0)
                return 2;
        } else {
            invocation.arguments.emplace_back(current);
        }
    }
    return -1;
}

int statusCommand(const Globals& globals,
                  const npowerctl::Config& config,
                  std::span<const std::string_view> arguments,
                  std::string_view program) {
    bool json{false};
    for (const auto& current : arguments) {
        if (current == "--json") {
            json = true;
        } else {
            std::println(stderr, "npowerctl: error: unknown argument \"{}\"", current);
            std::println(stderr, "usage: {} status [--json]", program);
            return 2;
        }
    }
    const auto result = npowerctl::printStatus(config, globals.sysfsRoot, json);
    return result ? 0 : 1;
}

int helpCommand(std::span<const std::string_view> arguments, std::string_view program) {
    if (arguments.empty()) {
        npowerctl::cli::printUsage(stdout, program);
        return 0;
    }
    if (npowerctl::cli::findCommand(arguments.front()) != nullptr) {
        npowerctl::cli::printCommandHelp(stdout, arguments.front());
        return 0;
    }
    std::println(stderr, "npowerctl: error: unknown command \"{}\"", arguments.front());
    npowerctl::cli::printShortUsage(stderr, program);
    return 2;
}

int gpuRunAlias(const Globals& globals, std::span<const std::string_view> arguments) {
    std::vector<std::string> child;
    child.reserve(arguments.size());
    for (const auto& argument : arguments)
        child.emplace_back(argument);
    npowerctl::GpuPaths paths = npowerctl::gpuPathsDefault();
    paths.sysfsRoot = globals.sysfsRoot;
    const auto result = npowerctl::gpuRun(paths, child);
    if (!result)
        return npowerctl::cli::reportError(result.error(), "gpu-run failed");
    return *result;
}

bool wantsHelp(std::span<const std::string_view> arguments) {
    return std::ranges::any_of(arguments, [](std::string_view argument) {
        return argument == "-h" || argument == "--help";
    });
}

int dispatch(const Invocation& invocation, std::string_view program) {
    using namespace npowerctl::cli;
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
        std::println("npowerctl {}", NPOWERCTL_VERSION);
        return 0;
    }

    const auto config = npowerctl::loadConfig(invocation.globals.layers);
    if (!config)
        return reportError(config.error(), "cannot read the configuration");
    const auto colorMode = invocation.color.value_or(
        npowerctl::parseColorMode(config->color).value_or(npowerctl::ColorMode::Auto));
    npowerctl::initColor(colorMode, isatty(STDOUT_FILENO) != 0, isatty(STDERR_FILENO) != 0);

    if (invocation.command == "status")
        return statusCommand(invocation.globals, *config, arguments, program);
    if (invocation.command == "policy")
        return commandPolicy(invocation.globals, *config, arguments, program);
    if (invocation.command == "display")
        return commandDisplay(invocation.globals, *config, arguments, program);
    if (invocation.command == "session")
        return commandSession(invocation.globals, *config, arguments, program);
    if (invocation.command == "config")
        return commandConfig(*config, arguments, program);
    if (invocation.command == "completion")
        return commandCompletion(arguments, program);
    if (invocation.command == "gpu")
        return commandGpu(invocation.globals, arguments, program);
    if (invocation.command == "gpu-run")
        return gpuRunAlias(invocation.globals, arguments);
    if (invocation.command == "watch")
        return commandWatch(invocation.globals, *config, arguments, program);

    std::println(stderr, "npowerctl: error: unknown command \"{}\"", invocation.command);
    if (const auto suggestion = suggestCommand(invocation.command))
        std::println(stderr, "Did you mean \"{}\"?", *suggestion);
    printShortUsage(stderr, program);
    printHint(stderr, program);
    return 2;
}

int run(int argc, char** argv) {
    Invocation invocation;
    const auto global = parseGlobalOptions(argc, argv, invocation);
    if (global.earlyCode >= 0)
        return global.earlyCode;
    if (const int commandCode = parseCommandLine(argc, argv, global.nextIndex, invocation);
        commandCode >= 0)
        return commandCode;
    return dispatch(invocation, argv[0]);
}

} // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& error) {
        const std::string message = std::string{"npowerctl: error: "} + error.what() + "\n";
        std::fwrite(message.data(), 1, message.size(), stderr);
        return 1;
    } catch (...) {
        constexpr std::string_view message{"npowerctl: error: unexpected failure\n"};
        std::fwrite(message.data(), 1, message.size(), stderr);
        return 1;
    }
}
