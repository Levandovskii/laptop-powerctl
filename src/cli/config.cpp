#include "niri-powerctl/cli.hpp"

#include "niri-powerctl/json.hpp"

#include <format>
#include <print>

namespace niri_powerctl::cli {
namespace {

int configShow(const niri_powerctl::Config& config, bool json) {
    if (!json) {
        for (const auto& [key, value] : niri_powerctl::configValues(config))
            std::println("{} = {}  [{}]", key, value, niri_powerctl::configOrigin(config, key));
        return 0;
    }
    std::string body;
    for (const auto& [key, value] : niri_powerctl::configValues(config)) {
        if (!body.empty())
            body += ',';
        body += std::format(R"("{}":{{"value":"{}","origin":"{}"}})",
                            key,
                            niri_powerctl::jsonEscape(value),
                            niri_powerctl::jsonEscape(niri_powerctl::configOrigin(config, key)));
    }
    std::println("{{{}}}", body);
    return 0;
}

int configValidate(const niri_powerctl::Config& config) {
    if (config.unknownKeys.empty() && config.invalidKeys.empty()) {
        std::println("configuration is valid");
        return 0;
    }
    for (const auto& key : config.unknownKeys)
        std::println(stderr, "niri-powerctl: error: unknown configuration key \"{}\"", key);
    for (const auto& key : config.invalidKeys)
        std::println(stderr, "niri-powerctl: error: invalid value for \"{}\"", key);
    return 2;
}

int configPath() {
    std::println("system: {}", niri_powerctl::systemConfigPath().string());
    std::println("user: {}", niri_powerctl::userConfigPath().string());
    return 0;
}

}

int commandConfig(const niri_powerctl::Config& config,
                  std::span<const std::string_view> arguments,
                  std::string_view program) {
    if (arguments.empty()) {
        std::println(stderr, "niri-powerctl: error: missing config subcommand");
        std::println(stderr, "usage: {} config <show|path|validate> [options]", program);
        return 2;
    }
    const std::string_view subcommand = arguments.front();
    bool json{false};
    for (std::size_t index = 1; index < arguments.size(); ++index) {
        if (arguments[index] == "--json") {
            json = true;
        } else {
            std::println(stderr, "niri-powerctl: error: unknown argument \"{}\"", arguments[index]);
            return 2;
        }
    }
    if (subcommand == "show")
        return configShow(config, json);
    if (subcommand == "path")
        return configPath();
    if (subcommand == "validate")
        return configValidate(config);
    std::println(stderr, "niri-powerctl: error: unknown config subcommand \"{}\"", subcommand);
    return 2;
}

}
