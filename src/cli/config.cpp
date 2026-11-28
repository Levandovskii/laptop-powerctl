#include "npowerctl/cli.hpp"

#include "npowerctl/json.hpp"

#include <format>
#include <print>

namespace npowerctl::cli {
namespace {

int configShow(const npowerctl::Config& config, bool json) {
    if (!json) {
        for (const auto& [key, value] : npowerctl::configValues(config))
            std::println("{} = {}  [{}]", key, value, npowerctl::configOrigin(config, key));
        return 0;
    }
    std::string body;
    for (const auto& [key, value] : npowerctl::configValues(config)) {
        if (!body.empty())
            body += ',';
        body += std::format(R"("{}":{{"value":"{}","origin":"{}"}})",
                            key,
                            npowerctl::jsonEscape(value),
                            npowerctl::jsonEscape(npowerctl::configOrigin(config, key)));
    }
    std::println("{{{}}}", body);
    return 0;
}

int configValidate(const npowerctl::Config& config) {
    if (config.unknownKeys.empty() && config.invalidKeys.empty()) {
        std::println("configuration is valid");
        return 0;
    }
    for (const auto& key : config.unknownKeys)
        std::println(stderr, "npowerctl: error: unknown configuration key \"{}\"", key);
    for (const auto& key : config.invalidKeys)
        std::println(stderr, "npowerctl: error: invalid value for \"{}\"", key);
    return 2;
}

int configPath() {
    std::println("system: {}", npowerctl::systemConfigPath().string());
    std::println("user: {}", npowerctl::userConfigPath().string());
    return 0;
}

} // namespace

int commandConfig(const npowerctl::Config& config,
                  std::span<const std::string_view> arguments,
                  std::string_view program) {
    if (arguments.empty()) {
        std::println(stderr, "npowerctl: error: missing config subcommand");
        std::println(stderr, "usage: {} config <show|path|validate> [options]", program);
        return 2;
    }
    const std::string_view subcommand = arguments.front();
    bool json{false};
    for (std::size_t index = 1; index < arguments.size(); ++index) {
        if (arguments[index] == "--json") {
            json = true;
        } else {
            std::println(stderr, "npowerctl: error: unknown argument \"{}\"", arguments[index]);
            return 2;
        }
    }
    if (subcommand == "show")
        return configShow(config, json);
    if (subcommand == "path")
        return configPath();
    if (subcommand == "validate")
        return configValidate(config);
    std::println(stderr, "npowerctl: error: unknown config subcommand \"{}\"", subcommand);
    return 2;
}

} // namespace npowerctl::cli
