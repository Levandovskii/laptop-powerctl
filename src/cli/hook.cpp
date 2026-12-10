#include "laptop-powerctl/cli.hpp"

#include "laptop-powerctl/hook.hpp"

#include <filesystem>
#include <print>
#include <unistd.h>

namespace laptop_powerctl::cli {
namespace {

int hookList() {
    const auto directory = laptop_powerctl::hooksDirectory();
    std::println("directory: {}", directory.string());
    std::error_code error;
    if (!std::filesystem::exists(directory, error)) {
        std::println("no hooks");
        return 0;
    }
    const auto entries = laptop_powerctl::listHooks(directory);
    if (entries.empty()) {
        std::println("no hooks");
        return 0;
    }
    for (const auto& entry : entries)
        std::println("  {}  {}", entry.name, laptop_powerctl::hookStateName(entry.state));
    return 0;
}

int hookRun(const laptop_powerctl::Config& config, std::string_view event) {
    if (::geteuid() == 0) {
        std::println(stderr, "hooks are skipped as root");
        return 0;
    }
    const auto report = laptop_powerctl::runHooks(config, event, false, ::geteuid());
    return report.failed ? 1 : 0;
}

}

int commandHook(const laptop_powerctl::Config& config,
                std::span<const std::string_view> arguments,
                std::string_view program) {
    if (arguments.empty()) {
        std::println(stderr, "laptop-powerctl: error: missing hook subcommand");
        std::println(stderr, "usage: {} hook <list|run> [options]", program);
        return 2;
    }
    const std::string_view subcommand = arguments.front();
    if (subcommand == "list") {
        if (arguments.size() != 1) {
            std::println(stderr, "laptop-powerctl: error: unknown argument \"{}\"", arguments[1]);
            std::println(stderr, "usage: {} hook list", program);
            return 2;
        }
        return hookList();
    }
    if (subcommand == "run") {
        if (arguments.size() != 2) {
            std::println(stderr, "laptop-powerctl: error: hook run needs ac or battery");
            std::println(stderr, "usage: {} hook run <ac|battery>", program);
            return 2;
        }
        const std::string_view event = arguments[1];
        if (event != "ac" && event != "battery") {
            std::println(stderr, "laptop-powerctl: error: invalid hook event \"{}\"", event);
            std::println(stderr, "usage: {} hook run <ac|battery>", program);
            return 2;
        }
        return hookRun(config, event);
    }
    std::println(stderr, "laptop-powerctl: error: unknown hook subcommand \"{}\"", subcommand);
    std::println(stderr, "usage: {} hook <list|run> [options]", program);
    return 2;
}

}
