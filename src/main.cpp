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
#include "powerctl/status.hpp"

namespace {

constexpr std::string_view VERSION{"2.0.0"};

void printUsage(std::FILE* stream, std::string_view program) {
    std::println(stream, "usage: {} [OPTIONS] <command> [arguments]", program);
    std::println(stream, "");
    std::println(stream, "commands:");
    std::println(stream, "  status [--json]   power source, charge, PPD profile, dGPU, display");
    std::println(stream, "  version           print version");
    std::println(stream, "  help [command]    print help");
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

}

int main(int argc, char** argv) {
    std::filesystem::path sysfsRoot{"/sys"};
    std::vector<std::filesystem::path> layers{powerctl::systemConfigPath(),
                                              powerctl::userConfigPath()};
    std::string_view command;
    std::vector<std::string_view> arguments;
    bool json = false;

    int index = 1;
    while (index < argc) {
        const std::string_view current{argv[index]};
        if (current == "--root" && index + 1 < argc) {
            sysfsRoot = argv[++index];
            index++;
        } else if (current == "--config" && index + 1 < argc) {
            layers.emplace_back(argv[++index]);
            index++;
        } else if (current == "--verbose") {
            powerctl::setVerbose(true);
            index++;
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

    command = argv[index++];
    while (index < argc) {
        const std::string_view current{argv[index]};
        if (current == "--json")
            json = true;
        else
            arguments.push_back(current);
        index++;
    }

    if (command == "help") {
        if (arguments.empty()) {
            printUsage(stdout, argv[0]);
            return 0;
        }
        if (arguments.front() == "status" || arguments.front() == "version" ||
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

    if (command == "status") {
        if (!arguments.empty()) {
            std::println(stderr, "powerctl: error: unexpected argument \"{}\"", arguments.front());
            std::println(stderr, "usage: {} status [--json]", argv[0]);
            return 2;
        }
        const auto config = powerctl::loadConfig(layers);
        if (!config)
            return 1;
        const auto result = powerctl::printStatus(*config, sysfsRoot, json);
        return result ? 0 : 1;
    }

    std::println(stderr, "powerctl: error: unknown command \"{}\"", command);
    printShortUsage(stderr, argv[0]);
    printHint(stderr, argv[0]);
    return 2;
}
