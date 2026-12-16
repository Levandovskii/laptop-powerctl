#include <cstdint>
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

enum class TokenStatus : std::uint8_t { NotHandled, Continue, Stop };

void collectRemainingArguments(int& index,
                               int argc,
                               char** argv,
                               laptop_powerctl::cli::Invocation& invocation) {
    while (index < argc)
        invocation.arguments.emplace_back(argv[index++]);
}

bool handlePassThrough(laptop_powerctl::cli::Invocation& invocation,
                       std::string_view current,
                       int& index,
                       int argc,
                       char** argv) {
    if (invocation.command == "gpu-run") {
        if (invocation.arguments.empty() && current == "--")
            ++index;
        collectRemainingArguments(index, argc, argv, invocation);
        return true;
    }
    if (invocation.command == "gpu" && invocation.arguments.empty() && current == "run") {
        invocation.arguments.emplace_back(current);
        ++index;
        if (index < argc && std::string_view{argv[index]} == "--")
            ++index;
        collectRemainingArguments(index, argc, argv, invocation);
        return true;
    }
    if (!invocation.command.empty() && current == "--") {
        ++index;
        collectRemainingArguments(index, argc, argv, invocation);
        return true;
    }
    return false;
}

TokenStatus parseColorToken(laptop_powerctl::cli::Invocation& invocation,
                            std::string_view current,
                            int argc,
                            char** argv,
                            int& index) {
    if (current.starts_with("--color=")) {
        if (parseColorOption(current.substr(8), invocation.color) != 0)
            return TokenStatus::Stop;
        ++index;
        return TokenStatus::Continue;
    }
    if (current == "--color" && index + 1 < argc) {
        if (parseColorOption(argv[index + 1], invocation.color) != 0)
            return TokenStatus::Stop;
        index += 2;
        return TokenStatus::Continue;
    }
    return TokenStatus::NotHandled;
}

TokenStatus parseFlagToken(laptop_powerctl::cli::Invocation& invocation,
                           bool haveCommand,
                           std::string_view current,
                           char** argv,
                           int& index,
                           laptop_powerctl::cli::ParseResult& result) {
    if (current == "--verbose" || current == "-v") {
        invocation.globals.verbose = true;
        laptop_powerctl::setVerbose(true);
        ++index;
        return TokenStatus::Continue;
    }
    if (current == "--quiet" || current == "-q") {
        invocation.globals.quiet = true;
        laptop_powerctl::setQuiet(true);
        ++index;
        return TokenStatus::Continue;
    }
    if (!haveCommand && current == "--version") {
        std::println("laptop-powerctl {}", LAPTOP_POWERCTL_VERSION);
        result.earlyCode = 0;
        return TokenStatus::Stop;
    }
    if (!haveCommand && (current == "-h" || current == "--help")) {
        laptop_powerctl::cli::printUsage(stdout, argv[0]);
        result.earlyCode = 0;
        return TokenStatus::Stop;
    }
    if (!haveCommand && current.starts_with('-')) {
        std::println(stderr, "laptop-powerctl: error: unknown option \"{}\"", current);
        laptop_powerctl::cli::printShortUsage(stderr, argv[0]);
        laptop_powerctl::cli::printHint(stderr, argv[0]);
        result.earlyCode = 2;
        return TokenStatus::Stop;
    }
    return TokenStatus::NotHandled;
}

TokenStatus parseToken(laptop_powerctl::cli::Invocation& invocation,
                       bool& haveCommand,
                       char** argv,
                       int argc,
                       int& index,
                       laptop_powerctl::cli::ParseResult& result) {
    const std::string_view current{argv[index]};
    if (!haveCommand && !current.starts_with('-')) {
        invocation.command = current;
        haveCommand = true;
        ++index;
        return TokenStatus::Continue;
    }
    if (current == "--root" && index + 1 < argc) {
        invocation.globals.sysfsRoot = argv[index + 1];
        index += 2;
        return TokenStatus::Continue;
    }
    if (current == "--config" && index + 1 < argc) {
        invocation.globals.layers.emplace_back(argv[index + 1]);
        invocation.globals.explicitLayers.emplace_back(argv[index + 1]);
        index += 2;
        return TokenStatus::Continue;
    }
    if (const auto color = parseColorToken(invocation, current, argc, argv, index);
        color != TokenStatus::NotHandled) {
        if (color == TokenStatus::Stop)
            result.earlyCode = 2;
        return color;
    }
    if (const auto flag = parseFlagToken(invocation, haveCommand, current, argv, index, result);
        flag != TokenStatus::NotHandled)
        return flag;
    invocation.arguments.emplace_back(current);
    ++index;
    return TokenStatus::Continue;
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
        if (haveCommand && handlePassThrough(invocation, current, index, argc, argv))
            break;
        if (parseToken(invocation, haveCommand, argv, argc, index, result) == TokenStatus::Stop)
            return result;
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
