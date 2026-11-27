#include "powerctl/cli.hpp"

#include "powerctl/json.hpp"

#include "powerctl/color.hpp"
#include "powerctl/power.hpp"
#include "powerctl/session.hpp"

#include <print>

namespace powerctl::cli {
namespace {

int sessionGet(const std::filesystem::path& include, std::span<const std::string_view> arguments) {
    bool json{false};
    for (std::size_t index = 1; index < arguments.size(); ++index) {
        if (arguments[index] == "--json") {
            json = true;
        } else {
            std::println(stderr, "powerctl: error: unknown argument \"{}\"", arguments[index]);
            return 2;
        }
    }
    const bool eco = powerctl::sessionIsEco(include);
    if (json) {
        std::println(R"({{"mode":"{}","include":"{}"}})",
                     eco ? "eco" : "normal",
                     powerctl::jsonEscape(include.string()));
        return 0;
    }
    std::println("mode: {} {} (affects the dGPU only; the profile follows the power source)",
                 eco ? powerctl::markerOn() : powerctl::markerOff(),
                 powerctl::paintOut(eco ? "eco" : "normal",
                                    eco ? powerctl::COLOR_GREEN : powerctl::COLOR_DIM));
    return 0;
}

int sessionSet(const Globals& globals,
               const powerctl::Config& config,
               const std::filesystem::path& include,
               std::span<const std::string_view> arguments,
               std::string_view program) {
    if (arguments.size() != 2) {
        std::println(stderr, "usage: {} session set <eco|normal|auto>", program);
        return 2;
    }
    const std::string_view mode = arguments[1];
    bool eco{false};
    if (mode == "auto") {
        eco = config.gpuEco &&
              powerctl::powerSourceOf(globals.sysfsRoot) == powerctl::PowerSource::Battery;
    } else if (mode == "eco") {
        eco = true;
    } else if (mode != "normal") {
        std::println(stderr, "powerctl: error: unknown session mode \"{}\"", mode);
        return 2;
    }
    const auto result = powerctl::sessionWrite(include, eco);
    if (!result)
        return reportError(result.error(), "cannot write the session include");
    std::println("session mode: {} (relogin required); the cpu profile is unchanged",
                 eco ? "eco" : "normal");
    return 0;
}

} // namespace

int commandSession(const Globals& globals,
                   const powerctl::Config& config,
                   std::span<const std::string_view> arguments,
                   std::string_view program) {
    if (arguments.empty()) {
        std::println(stderr, "powerctl: error: missing session subcommand");
        std::println(stderr, "usage: {} session <get|set> [options]", program);
        return 2;
    }
    const std::string_view subcommand = arguments.front();
    const auto include = powerctl::sessionIncludePath();
    if (include.empty())
        return reportError(powerctl::Error::NotFound, "cannot resolve the niri config path");
    if (subcommand == "get")
        return sessionGet(include, arguments);
    if (subcommand == "set")
        return sessionSet(globals, config, include, arguments, program);
    std::println(stderr, "powerctl: error: unknown session subcommand \"{}\"", subcommand);
    std::println(stderr, "usage: {} session <get|set> [options]", program);
    return 2;
}

} // namespace powerctl::cli
