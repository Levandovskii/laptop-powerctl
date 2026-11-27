#include <algorithm>
#include <array>
#include <exception>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

#include "powerctl/cli.hpp"
#include "powerctl/color.hpp"
#include "powerctl/config.hpp"
#include "powerctl/gpu.hpp"
#include "powerctl/status.hpp"
#include "powerctl/log.hpp"
#include "powerctl/version.hpp"

namespace {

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


}

int main(int argc, char** argv) {
    using namespace powerctl::cli;

    Globals globals;
    std::optional<powerctl::ColorMode> colorOption;
    globals.layers = {powerctl::systemConfigPath(), powerctl::userConfigPath()};

    int index = 1;
    while (index < argc) {
        const std::string_view current{argv[index]};
        if (current == "--root" && index + 1 < argc) {
            globals.sysfsRoot = argv[++index];
            ++index;
        } else if (current == "--config" && index + 1 < argc) {
            globals.layers.emplace_back(argv[++index]);
            ++index;
        } else if (current.starts_with("--color=")) {
            const auto mode =
                powerctl::parseColorMode(current.substr(std::string_view{"--color="}.size()));
            if (!mode) {
                std::println(stderr, "powerctl: error: --color expects auto, always or never");
                return 2;
            }
            colorOption = *mode;
            ++index;
        } else if (current == "--color" && index + 1 < argc) {
            const auto mode = powerctl::parseColorMode(argv[index + 1]);
            if (!mode) {
                std::println(stderr, "powerctl: error: --color expects auto, always or never");
                return 2;
            }
            colorOption = *mode;
            index += 2;
        } else if (current == "--verbose") {
            globals.verbose = true;
            powerctl::setVerbose(true);
            ++index;
        } else if (current == "-h" || current == "--help") {
            printUsage(stdout, argv[0]);
            return 0;
        } else if (current.starts_with('-')) {
            std::println(stderr, "powerctl: error: unknown option \"{}\"", current);
            printShortUsage(stderr, argv[0]);
            printHint(stderr, argv[0]);
            return 2;
        } else {
            break;
        }
    }

    if (index >= argc) {
        printShortUsage(stderr, argv[0]);
        printHint(stderr, argv[0]);
        return 2;
    }

    std::string_view command{argv[index++]};
    std::vector<std::string_view> arguments;
    const bool passThrough = command == "gpu-run" || (command == "gpu" && index < argc &&
                                                      std::string_view{argv[index]} == "run");
    while (index < argc) {
        const std::string_view current{argv[index++]};
        if (current == "--verbose") {
            powerctl::setVerbose(true);
            continue;
        }
        if (current.starts_with("--color=")) {
            const auto mode = powerctl::parseColorMode(current.substr(std::string_view{"--color="}.size()));
            if (!mode) {
                std::println(stderr, "powerctl: error: --color expects auto, always or never");
                return 2;
            }
            colorOption = *mode;
            continue;
        }
        arguments.emplace_back(current);
    }

    if (!passThrough) {
        for (const auto argument : arguments) {
            if (argument == "-h" || argument == "--help") {
                if (findCommand(command) != nullptr)
                    printCommandHelp(stdout, command);
                else
                    printUsage(stdout, argv[0]);
                return 0;
            }
        }
    }

    if (command == "help") {
        if (arguments.empty()) {
            printUsage(stdout, argv[0]);
            return 0;
        }
        if (findCommand(arguments.front()) != nullptr) {
            printCommandHelp(stdout, arguments.front());
            return 0;
        }
        std::println(stderr, "powerctl: error: unknown command \"{}\"", arguments.front());
        printShortUsage(stderr, argv[0]);
        return 2;
    }

    if (command == "version") {
        std::println("powerctl {}", POWERCTL_VERSION);
        return 0;
    }

    const auto config = powerctl::loadConfig(globals.layers);
    if (!config)
        return reportError(config.error(), "cannot read the configuration");

    const auto colorMode = colorOption.value_or(
        powerctl::parseColorMode(config->color).value_or(powerctl::ColorMode::Auto));
    powerctl::initColor(colorMode, isatty(STDOUT_FILENO) != 0, isatty(STDERR_FILENO) != 0);

    if (command == "status") {
        bool json{false};
        for (const auto& current : arguments) {
            if (current == "--json") {
                json = true;
            } else {
                std::println(stderr, "powerctl: error: unknown argument \"{}\"", current);
                std::println(stderr, "usage: {} status [--json]", argv[0]);
                return 2;
            }
        }
        const auto result = powerctl::printStatus(*config, globals.sysfsRoot, json);
        return result ? 0 : 1;
    }

    if (command == "policy")
        return commandPolicy(globals, *config, arguments, argv[0]);

    if (command == "display")
        return commandDisplay(globals, *config, arguments, argv[0]);

    if (command == "session")
        return commandSession(globals, *config, arguments, argv[0]);

    if (command == "config")
        return commandConfig(*config, arguments, argv[0]);

    if (command == "completion")
        return commandCompletion(arguments, argv[0]);

    if (command == "gpu")
        return commandGpu(globals, arguments, argv[0]);

    if (command == "gpu-run") {
        std::vector<std::string> child;
        child.reserve(arguments.size());
        for (const auto& argument : arguments)
            child.emplace_back(argument);
        powerctl::GpuPaths paths = powerctl::gpuPathsDefault();
        paths.sysfsRoot = globals.sysfsRoot;
        const auto result = powerctl::gpuRun(paths, child);
        if (!result)
            return reportError(result.error(), "gpu-run failed");
        return *result;
    }

    if (command == "watch")
        return commandWatch(globals, *config, arguments, argv[0]);

    std::println(stderr, "powerctl: error: unknown command \"{}\"", command);
    if (const auto suggestion = suggestCommand(command))
        std::println(stderr, "Did you mean \"{}\"?", *suggestion);
    printShortUsage(stderr, argv[0]);
    printHint(stderr, argv[0]);
    return 2;
}

