#include <cstdio>
#include <cstring>
#include <filesystem>
#include <print>
#include <string>
#include <string_view>
#include <vector>

#include "powerctl/config.hpp"
#include "powerctl/error.hpp"
#include "powerctl/log.hpp"
#include "powerctl/power.hpp"
#include "powerctl/status.hpp"
#include "powerctl/watch.hpp"

namespace {

constexpr std::string_view VERSION{"2.0.0"};

struct Globals {
    std::filesystem::path sysfsRoot{"/sys"};
    std::vector<std::filesystem::path> layers;
    bool verbose{false};
};

void printUsage(std::FILE* stream, std::string_view program) {
    std::println(stream, "usage: {} [OPTIONS] <command> [arguments]", program);
    std::println(stream, "");
    std::println(stream, "commands:");
    std::println(stream, "  status [--json]              power source, charge, PPD profile, dGPU");
    std::println(stream, "  policy apply [--source <ac|battery|auto>] [--dry-run]");
    std::println(stream, "  policy show [--json]         resolved policy for the current source");
    std::println(stream, "  watch [--once]               follow AC/battery in the foreground");
    std::println(stream, "  watch reload                 ask the running daemon to re-apply");
    std::println(stream, "  version                      print version");
    std::println(stream, "  help [command]               print help");
    std::println(stream, "");
    std::println(stream, "options:");
    std::println(stream, "  --root <dir>      sysfs root (default: /sys)");
    std::println(stream, "  --config <file>   extra config layer, applied last");
    std::println(stream, "  --verbose         log info messages to stderr");
    std::println(stream, "  -h, --help        print this help");
}

void printShortUsage(std::FILE* stream, std::string_view program) {
    std::println(stream, "usage: {} [OPTIONS] <command> [arguments]", program);
}

void printHint(std::FILE* stream, std::string_view program) {
    std::println(stream, "Run '{} --help' for details.", program);
}

int exitCodeFor(powerctl::Error error) {
    switch (error) {
    case powerctl::Error::Usage:
        return 2;
    case powerctl::Error::Busy:
        return 3;
    default:
        return 1;
    }
}

int reportError(powerctl::Error error, std::string_view message) {
    std::println(stderr, "powerctl: error: {}", message);
    return exitCodeFor(error);
}

std::expected<powerctl::PowerSource, powerctl::Error> parseSource(std::string_view name,
                                                                  const Globals& globals) {
    if (name.empty() || name == "auto")
        return powerctl::powerSourceOf(globals.sysfsRoot);
    if (name == "ac")
        return powerctl::PowerSource::Ac;
    if (name == "battery")
        return powerctl::PowerSource::Battery;
    return std::unexpected(powerctl::Error::Usage);
}

int commandPolicy(const Globals& globals,
                  const powerctl::Config& config,
                  std::span<const std::string_view> arguments,
                  std::string_view program) {
    if (arguments.empty()) {
        std::println(stderr, "powerctl: error: missing policy subcommand");
        std::println(stderr, "usage: {} policy <apply|show> [options]", program);
        return 2;
    }
    const std::string_view subcommand = arguments.front();
    bool json{false};
    bool dryRun{false};
    std::string_view sourceName{"auto"};
    for (std::size_t index = 1; index < arguments.size(); ++index) {
        const std::string_view current = arguments[index];
        if (current == "--json") {
            json = true;
        } else if (current == "--dry-run") {
            dryRun = true;
        } else if (current == "--source" && index + 1 < arguments.size()) {
            sourceName = arguments[++index];
        } else {
            std::println(stderr, "powerctl: error: unknown argument \"{}\"", current);
            std::println(stderr, "usage: {} policy {} [options]", program, subcommand);
            return 2;
        }
    }
    if (subcommand == "apply") {
        const auto source = parseSource(sourceName, globals);
        if (!source)
            return reportError(source.error(), "invalid power source");
        const auto result = powerctl::applyPolicy(config, globals.sysfsRoot, *source, dryRun);
        if (!result)
            return reportError(result.error(), "cannot apply the policy");
        return 0;
    }
    if (subcommand == "show") {
        const auto source = parseSource(sourceName, globals);
        if (!source)
            return reportError(source.error(), "invalid power source");
        powerctl::printPolicy(config, *source, json);
        return 0;
    }
    std::println(stderr, "powerctl: error: unknown policy subcommand \"{}\"", subcommand);
    std::println(stderr, "usage: {} policy <apply|show> [options]", program);
    return 2;
}

int commandWatch(const Globals& globals,
                 const powerctl::Config& config,
                 std::span<const std::string_view> arguments,
                 std::string_view program) {
    bool once{false};
    for (const auto& current : arguments) {
        if (current == "--once") {
            once = true;
        } else if (current == "reload") {
            const auto result = powerctl::watchReload(powerctl::watchLockPath());
            if (!result) {
                if (result.error() == powerctl::Error::NotFound)
                    return reportError(result.error(), "no running watch instance");
                return reportError(result.error(), "cannot signal the watch instance");
            }
            return 0;
        } else {
            std::println(stderr, "powerctl: error: unknown argument \"{}\"", current);
            std::println(stderr, "usage: {} watch [--once] | watch reload", program);
            return 2;
        }
    }
    const auto result = powerctl::runWatch(config, globals.sysfsRoot, once);
    if (!result) {
        if (result.error() == powerctl::Error::Busy)
            return reportError(result.error(), "another watch instance is already running");
        return reportError(result.error(), "watch failed");
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    Globals globals;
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

    const std::string_view command{argv[index++]};
    std::vector<std::string_view> arguments;
    while (index < argc) {
        const std::string_view current{argv[index++]};
        if (current == "--verbose") {
            powerctl::setVerbose(true);
            continue;
        }
        arguments.emplace_back(current);
    }

    if (command == "help") {
        if (arguments.empty() || arguments.front() == "status" || arguments.front() == "policy" ||
            arguments.front() == "watch" || arguments.front() == "version" ||
            arguments.front() == "help") {
            printUsage(stdout, argv[0]);
            return 0;
        }
        std::println(stderr, "powerctl: error: unknown command \"{}\"", arguments.front());
        printShortUsage(stderr, argv[0]);
        return 2;
    }

    if (command == "version") {
        std::println("powerctl {}", VERSION);
        return 0;
    }

    const auto config = powerctl::loadConfig(globals.layers);
    if (!config)
        return reportError(config.error(), "cannot read the configuration");

    if (command == "status") {
        bool json{false};
        for (const auto& current : arguments) {
            if (current == "--json")
                json = true;
            else {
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

    if (command == "watch")
        return commandWatch(globals, *config, arguments, argv[0]);

    std::println(stderr, "powerctl: error: unknown command \"{}\"", command);
    printShortUsage(stderr, argv[0]);
    printHint(stderr, argv[0]);
    return 2;
}
