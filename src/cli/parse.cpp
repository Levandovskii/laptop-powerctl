#include <cstdio>
#include <optional>
#include <print>
#include <string_view>
#include <vector>

#include "laptop-powerctl/cli.hpp"
#include "laptop-powerctl/cli_parse.hpp"
#include "laptop-powerctl/color.hpp"
#include "laptop-powerctl/config.hpp"
#include "laptop-powerctl/log.hpp"
#include "laptop-powerctl/version.hpp"

namespace {

int parseColorOption(std::string_view value, std::optional<laptop_powerctl::ColorMode>& color) {
    const auto mode = laptop_powerctl::parseColorMode(value);
    if (!mode) {
        std::println(stderr, "laptop-powerctl: error: --color expects auto, always or never");
        return 2;
    }
    color = *mode;
    return 0;
}

}

namespace laptop_powerctl::cli {

ParseResult parseInvocation(int argc, char** argv, Invocation& invocation) {
    setPlanToStderr(false);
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
        if (haveCommand && invocation.command == "gpu-run") {
            if (invocation.arguments.empty() && current == "--")
                ++index;
            while (index < argc)
                invocation.arguments.emplace_back(argv[index++]);
            break;
        }
        if (haveCommand && invocation.command == "gpu" && invocation.arguments.empty() &&
            current == "run") {
            invocation.arguments.emplace_back(current);
            ++index;
            if (index < argc && std::string_view{argv[index]} == "--")
                ++index;
            while (index < argc)
                invocation.arguments.emplace_back(argv[index++]);
            break;
        }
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
            invocation.globals.explicitLayers.emplace_back(argv[index + 1]);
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

}
