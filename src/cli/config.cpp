#include "laptop-powerctl/cli.hpp"

#include "laptop-powerctl/json.hpp"

#include <format>
#include <print>

namespace laptop_powerctl::cli {
namespace {

int configShow(const laptop_powerctl::Config& config, bool json) {
    if (!json) {
        for (const auto& [key, value] : laptop_powerctl::configValues(config))
            std::println("{} = {}  [{}]",
                         key,
                         value.empty() ? "(empty)" : value,
                         laptop_powerctl::configOrigin(config, key));
        return 0;
    }
    std::string body;
    for (const auto& [key, value] : laptop_powerctl::configValues(config)) {
        if (!body.empty())
            body += ',';
        body +=
            std::format(R"("{}":{{"value":"{}","origin":"{}"}})",
                        key,
                        laptop_powerctl::jsonEscape(value),
                        laptop_powerctl::jsonEscape(laptop_powerctl::configOrigin(config, key)));
    }
    std::println("{{{}}}", body);
    return 0;
}

int configValidate(const laptop_powerctl::Config& config) {
    if (config.unknownKeys.empty() && config.invalidKeys.empty()) {
        std::println("configuration is valid");
        return 0;
    }
    for (const auto& key : config.unknownKeys)
        std::println(stderr, "laptop-powerctl: error: unknown configuration key \"{}\"", key);
    for (const auto& key : config.invalidKeys)
        std::println(stderr, "laptop-powerctl: error: invalid value for \"{}\"", key);
    return 2;
}

int configPath() {
    std::println("system: {}", laptop_powerctl::systemConfigPath().string());
    std::println("user: {}", laptop_powerctl::userConfigPath().string());
    return 0;
}

}

int commandConfig(const laptop_powerctl::Config& config,
                  std::span<const std::string_view> arguments,
                  std::string_view program) {
    if (arguments.empty()) {
        std::println(stderr, "laptop-powerctl: error: missing config subcommand");
        std::println(stderr, "usage: {} config <show|path|validate> [options]", program);
        return 2;
    }
    const std::string_view subcommand = arguments.front();
    if (subcommand != "show" && subcommand != "path" && subcommand != "validate") {
        std::println(
            stderr, "laptop-powerctl: error: unknown config subcommand \"{}\"", subcommand);
        return 2;
    }
    bool json{false};
    if (subcommand == "show") {
        for (std::size_t index = 1; index < arguments.size(); ++index) {
            if (arguments[index] == "--json") {
                json = true;
            } else {
                std::println(
                    stderr, "laptop-powerctl: error: unknown argument \"{}\"", arguments[index]);
                return 2;
            }
        }
    } else if (arguments.size() > 1) {
        std::println(stderr, "laptop-powerctl: error: unknown argument \"{}\"", arguments[1]);
        return 2;
    }
    if (subcommand == "show")
        return configShow(config, json);
    if (subcommand == "path")
        return configPath();
    return configValidate(config);
}

}
