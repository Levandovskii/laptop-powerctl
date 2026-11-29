#include "npowerctl/cli.hpp"

#include "npowerctl/gpu.hpp"
#include "npowerctl/json.hpp"

#include "npowerctl/color.hpp"
#include "npowerctl/power.hpp"
#include "npowerctl/session.hpp"

#include <print>
#include <vector>

namespace npowerctl::cli {
namespace {

int sessionGet(const std::filesystem::path& include, std::span<const std::string_view> arguments) {
    bool json{false};
    for (std::size_t index = 1; index < arguments.size(); ++index) {
        if (arguments[index] == "--json") {
            json = true;
        } else {
            std::println(stderr, "npowerctl: error: unknown argument \"{}\"", arguments[index]);
            return 2;
        }
    }
    const bool eco = npowerctl::sessionIsEco(include);
    if (json) {
        std::println(R"({{"mode":"{}","include":"{}"}})",
                     eco ? "eco" : "normal",
                     npowerctl::jsonEscape(include.string()));
        return 0;
    }
    std::println("mode: {} {} (affects the dGPU only; the profile follows the power source)",
                 eco ? npowerctl::markerOn() : npowerctl::markerOff(),
                 npowerctl::paintOut(eco ? "eco" : "normal",
                                     eco ? npowerctl::COLOR_GREEN : npowerctl::COLOR_DIM));
    return 0;
}

int sessionSet(const Globals& globals,
               const npowerctl::Config& config,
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
              npowerctl::powerSourceOf(globals.sysfsRoot) == npowerctl::PowerSource::Battery;
    } else if (mode == "eco") {
        eco = true;
    } else if (mode != "normal") {
        std::println(stderr, "npowerctl: error: unknown session mode \"{}\"", mode);
        return 2;
    }
    std::vector<std::string> nodes;
    if (eco) {
        npowerctl::GpuPaths paths = npowerctl::gpuPathsDefault();
        paths.sysfsRoot = globals.sysfsRoot;
        nodes = npowerctl::gpuDrmNodes(npowerctl::gpuDetect(paths));
        if (nodes.empty())
            return reportError(npowerctl::Error::Unsupported,
                               "cannot find the discrete GPU DRM nodes; run `npowerctl gpu on` "
                               "once and retry");
    }
    const auto result = npowerctl::sessionWrite(include, eco, nodes);
    if (!result)
        return reportError(result.error(), "cannot write the session include");
    std::println("session mode: {} (relogin required); the cpu profile is unchanged",
                 eco ? "eco" : "normal");
    return 0;
}

}

int commandSession(const Globals& globals,
                   const npowerctl::Config& config,
                   std::span<const std::string_view> arguments,
                   std::string_view program) {
    if (arguments.empty()) {
        std::println(stderr, "npowerctl: error: missing session subcommand");
        std::println(stderr, "usage: {} session <get|set> [options]", program);
        return 2;
    }
    const std::string_view subcommand = arguments.front();
    const auto include = npowerctl::sessionIncludePath();
    if (include.empty())
        return reportError(npowerctl::Error::NotFound, "cannot resolve the niri config path");
    if (subcommand == "get")
        return sessionGet(include, arguments);
    if (subcommand == "set")
        return sessionSet(globals, config, include, arguments, program);
    std::println(stderr, "npowerctl: error: unknown session subcommand \"{}\"", subcommand);
    std::println(stderr, "usage: {} session <get|set> [options]", program);
    return 2;
}

}
