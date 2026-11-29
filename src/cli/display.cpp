#include "niri-powerctl/cli.hpp"

#include "niri-powerctl/json.hpp"

#include "niri-powerctl/display.hpp"
#include "niri-powerctl/niri.hpp"

#include <charconv>
#include <optional>
#include <print>

namespace niri_powerctl::cli {
namespace {

struct DisplayOptions {
    bool json{false};
    bool dryRun{false};
    std::optional<double> refresh;
    std::optional<bool> vrr;
};

bool parseRefreshValue(std::string_view text, double& value) {
    const auto [pointer, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && pointer == text.data() + text.size();
}

int parseDisplayOptions(std::span<const std::string_view> arguments,
                        DisplayOptions& options,
                        std::string_view program,
                        std::string_view subcommand) {
    for (std::size_t index = 1; index < arguments.size(); ++index) {
        const std::string_view current = arguments[index];
        if (current == "--json") {
            options.json = true;
        } else if (current == "--dry-run") {
            options.dryRun = true;
        } else if (current == "--refresh" && index + 1 < arguments.size()) {
            double value{};
            if (!parseRefreshValue(arguments[++index], value)) {
                std::println(stderr, "niri-powerctl: error: invalid refresh rate");
                return 2;
            }
            options.refresh = value;
        } else if (current == "--vrr" && index + 1 < arguments.size()) {
            const std::string_view value = arguments[++index];
            if (value == "on") {
                options.vrr = true;
            } else if (value == "off") {
                options.vrr = false;
            } else {
                std::println(stderr, "niri-powerctl: error: --vrr expects on or off");
                return 2;
            }
        } else {
            std::println(stderr, "niri-powerctl: error: unknown argument \"{}\"", current);
            std::println(stderr, "usage: {} display {} [options]", program, subcommand);
            return 2;
        }
    }
    return 0;
}

void printDisplayJson(const niri_powerctl::OutputState& output) {
    std::string modes;
    for (const auto& mode : output.modes) {
        if (!modes.empty())
            modes += ',';
        modes += std::format("\"{}\"", niri_powerctl::jsonEscape(mode));
    }
    std::println(
        "{{\"output\":\"{}\",\"mode\":{},\"refresh_hz\":{},\"vrr\":{},\"vrr_supported\":{},"
        "\"modes\":[{}]}}",
        niri_powerctl::jsonEscape(output.name),
        output.mode.empty() ? "null"
                            : std::format("\"{}\"", niri_powerctl::jsonEscape(output.mode)),
        output.refreshHz ? std::format("{}", *output.refreshHz) : "null",
        output.vrrEnabled,
        output.vrrSupported,
        modes);
}

int displayGet(const niri_powerctl::Config& config, const DisplayOptions& options) {
    if (options.refresh || options.vrr || options.dryRun) {
        std::println(stderr, "niri-powerctl: error: get takes only --json");
        return 2;
    }
    const auto output = niri_powerctl::currentOutput(config.outputName);
    if (!output)
        return reportError(output.error(), "cannot read the niri output state");
    if (options.json) {
        printDisplayJson(*output);
        return 0;
    }
    std::println("output: {}", output->name);
    std::println("mode: {}", output->modeLine);
    if (output->refreshHz)
        std::println("refresh_hz: {}", *output->refreshHz);
    std::println("vrr: {}, {}",
                 output->vrrSupported ? "supported" : "unsupported",
                 output->vrrEnabled ? "enabled" : "disabled");
    return 0;
}

int displaySet(const niri_powerctl::Config& config, const DisplayOptions& options) {
    if (!options.refresh && !options.vrr) {
        std::println(stderr, "niri-powerctl: error: nothing to change, pass --refresh or --vrr");
        return 2;
    }
    if (options.refresh) {
        const auto result = niri_powerctl::setRefresh(config, *options.refresh, options.dryRun);
        if (!result)
            return reportError(result.error(), "cannot set the refresh rate");
    }
    if (options.vrr) {
        const auto result = niri_powerctl::setVrr(config, *options.vrr, options.dryRun);
        if (!result)
            return reportError(result.error(), "cannot set variable refresh rate");
    }
    return 0;
}

}

int commandDisplay(const Globals& globals,
                   const niri_powerctl::Config& config,
                   std::span<const std::string_view> arguments,
                   std::string_view program) {
    (void)globals;
    if (arguments.empty()) {
        std::println(stderr, "niri-powerctl: error: missing display subcommand");
        std::println(stderr, "usage: {} display <get|set> [options]", program);
        return 2;
    }
    const std::string_view subcommand = arguments.front();
    DisplayOptions options;
    if (const int code = parseDisplayOptions(arguments, options, program, subcommand); code != 0)
        return code;
    if (subcommand == "get")
        return displayGet(config, options);
    if (subcommand == "set")
        return displaySet(config, options);
    std::println(stderr, "niri-powerctl: error: unknown display subcommand \"{}\"", subcommand);
    std::println(stderr, "usage: {} display <get|set> [options]", program);
    return 2;
}

}
