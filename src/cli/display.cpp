#include "powerctl/cli.hpp"

#include "powerctl/json.hpp"

#include "powerctl/display.hpp"
#include "powerctl/niri.hpp"

#include <charconv>
#include <print>

namespace powerctl::cli {

bool parseRefreshValue(std::string_view text, double& value) {
    const auto [pointer, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && pointer == text.data() + text.size();
}

int commandDisplay(const Globals& globals, const powerctl::Config& config,
                   std::span<const std::string_view> arguments, std::string_view program) {
    if (arguments.empty()) {
        std::println(stderr, "powerctl: error: missing display subcommand");
        std::println(stderr, "usage: {} display <get|set> [options]", program);
        return 2;
    }
    (void)globals;
    const std::string_view subcommand = arguments.front();
    bool json{false};
    bool dryRun{false};
    std::optional<double> refresh;
    std::optional<bool> vrr;
    for (std::size_t index = 1; index < arguments.size(); ++index) {
        const std::string_view current = arguments[index];
        if (current == "--json") {
            json = true;
        } else if (current == "--dry-run") {
            dryRun = true;
        } else if (current == "--refresh" && index + 1 < arguments.size()) {
            double value{};
            if (!parseRefreshValue(arguments[++index], value)) {
                std::println(stderr, "powerctl: error: invalid refresh rate");
                return 2;
            }
            refresh = value;
        } else if (current == "--vrr" && index + 1 < arguments.size()) {
            const std::string_view value = arguments[++index];
            if (value == "on") {
                vrr = true;
            } else if (value == "off") {
                vrr = false;
            } else {
                std::println(stderr, "powerctl: error: --vrr expects on or off");
                return 2;
            }
        } else {
            std::println(stderr, "powerctl: error: unknown argument \"{}\"", current);
            std::println(stderr, "usage: {} display {} [options]", program, subcommand);
            return 2;
        }
    }
    if (subcommand == "get") {
        if (refresh || vrr || dryRun) {
            std::println(stderr, "powerctl: error: get takes only --json");
            return 2;
        }
        const auto output = powerctl::currentOutput(config.outputName);
        if (!output)
            return reportError(output.error(), "cannot read the niri output state");
        if (json) {
            std::string modes;
            for (const auto& mode : output->modes) {
                if (!modes.empty())
                    modes += ',';
                modes += std::format("\"{}\"", powerctl::jsonEscape(mode));
            }
            std::println(
                "{{\"output\":\"{}\",\"mode\":{},\"refresh_hz\":{},\"vrr\":{},\"vrr_supported\":{},"
                "\"modes\":[{}]}}",
                powerctl::jsonEscape(output->name),
                output->mode.empty() ? "null"
                                     : std::format("\"{}\"", powerctl::jsonEscape(output->mode)),
                output->refreshHz ? std::format("{}", *output->refreshHz) : "null",
                output->vrrEnabled, output->vrrSupported, modes);
            return 0;
        }
        std::println("output: {}", output->name);
        std::println("mode: {}", output->modeLine);
        if (output->refreshHz)
            std::println("refresh_hz: {}", *output->refreshHz);
        std::println("vrr: {}, {}", output->vrrSupported ? "supported" : "unsupported",
                     output->vrrEnabled ? "enabled" : "disabled");
        return 0;
    }
    if (subcommand == "set") {
        if (!refresh && !vrr) {
            std::println(stderr, "powerctl: error: nothing to change, pass --refresh or --vrr");
            return 2;
        }
        if (refresh) {
            const auto result = powerctl::setRefresh(config, *refresh, dryRun);
            if (!result)
                return reportError(result.error(), "cannot set the refresh rate");
        }
        if (vrr) {
            const auto result = powerctl::setVrr(config, *vrr, dryRun);
            if (!result)
                return reportError(result.error(), "cannot set variable refresh rate");
        }
        return 0;
    }
    std::println(stderr, "powerctl: error: unknown display subcommand \"{}\"", subcommand);
    std::println(stderr, "usage: {} display <get|set> [options]", program);
    return 2;
}


}
