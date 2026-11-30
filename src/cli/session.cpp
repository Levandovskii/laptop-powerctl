#include "niri-powerctl/cli.hpp"

#include "niri-powerctl/gpu.hpp"
#include "niri-powerctl/json.hpp"

#include "niri-powerctl/color.hpp"
#include "niri-powerctl/power.hpp"
#include "niri-powerctl/session.hpp"

#include <print>
#include <unistd.h>
#include <vector>

namespace niri_powerctl::cli {
namespace {

int sessionGet(const std::filesystem::path& include, std::span<const std::string_view> arguments) {
    bool json{false};
    for (std::size_t index = 1; index < arguments.size(); ++index) {
        if (arguments[index] == "--json") {
            json = true;
        } else {
            std::println(stderr, "niri-powerctl: error: unknown argument \"{}\"", arguments[index]);
            return 2;
        }
    }
    const bool eco = niri_powerctl::sessionIsEco(include);
    if (json) {
        std::println(R"({{"mode":"{}","include":"{}"}})",
                     eco ? "eco" : "normal",
                     niri_powerctl::jsonEscape(include.string()));
        return 0;
    }
    std::println(
        "mode: {} {}",
        eco ? niri_powerctl::markerOn() : niri_powerctl::markerOff(),
        niri_powerctl::paintOut(eco ? "eco" : "normal",
                                eco ? niri_powerctl::COLOR_GREEN : niri_powerctl::COLOR_DIM));
    return 0;
}

int sessionSet(const Globals& globals,
               const niri_powerctl::Config& config,
               const std::filesystem::path& include,
               std::span<const std::string_view> arguments,
               std::string_view program) {
    if (arguments.size() != 2) {
        std::println(stderr, "usage: {} session set <eco|normal|auto>", program);
        return 2;
    }
    if (geteuid() == 0)
        return reportError(niri_powerctl::Error::Usage,
                           "run session set as your desktop user; the setuid helper performs the "
                           "privileged step");
    const std::string_view mode = arguments[1];
    bool eco{false};
    if (mode == "auto") {
        eco = config.gpuEco && niri_powerctl::powerSourceOf(globals.sysfsRoot) ==
                                   niri_powerctl::PowerSource::Battery;
    } else if (mode == "eco") {
        eco = true;
    } else if (mode != "normal") {
        std::println(stderr, "niri-powerctl: error: unknown session mode \"{}\"", mode);
        return 2;
    }
    std::vector<std::string> nodes;
    if (eco) {
        niri_powerctl::GpuPaths paths = niri_powerctl::gpuPathsDefault();
        paths.sysfsRoot = globals.sysfsRoot;
        nodes = niri_powerctl::gpuDrmNodes(niri_powerctl::gpuDetect(paths));
        if (nodes.empty()) {
            const auto loaded = niri_powerctl::gpuLoad(paths, false);
            if (loaded)
                nodes = niri_powerctl::gpuDrmNodes(niri_powerctl::gpuDetect(paths));
            else
                std::println(stderr,
                             "warning: cannot load the discrete GPU to detect its DRM nodes: {}",
                             niri_powerctl::describe(loaded.error()));
        }
        if (nodes.empty())
            std::println(stderr,
                         "warning: the discrete GPU DRM nodes are missing; the eco session is "
                         "written without ignore-drm-device and will not keep niri away from the "
                         "GPU until `niri-powerctl gpu on` creates them");
    } else {
        niri_powerctl::GpuPaths paths = niri_powerctl::gpuPathsDefault();
        paths.sysfsRoot = globals.sysfsRoot;
        if (niri_powerctl::gpuStateOf(paths) == niri_powerctl::GpuState::Partial) {
            const auto loaded = niri_powerctl::gpuLoad(paths, false);
            if (!loaded)
                std::println(stderr,
                             "warning: cannot finish loading the discrete GPU for the normal "
                             "session: {}",
                             niri_powerctl::describe(loaded.error()));
        }
    }
    const auto result = niri_powerctl::sessionWrite(include, eco, nodes);
    if (!result)
        return reportError(result.error(), "cannot write the session include");
    std::println("session mode: {} (relogin required)", eco ? "eco" : "normal");
    return 0;
}

}

int commandSession(const Globals& globals,
                   const niri_powerctl::Config& config,
                   std::span<const std::string_view> arguments,
                   std::string_view program) {
    if (arguments.empty()) {
        std::println(stderr, "niri-powerctl: error: missing session subcommand");
        std::println(stderr, "usage: {} session <get|set> [options]", program);
        return 2;
    }
    const std::string_view subcommand = arguments.front();
    const auto include = niri_powerctl::sessionIncludePath();
    if (include.empty())
        return reportError(niri_powerctl::Error::NotFound, "cannot resolve the niri config path");
    if (subcommand == "get")
        return sessionGet(include, arguments);
    if (subcommand == "set")
        return sessionSet(globals, config, include, arguments, program);
    std::println(stderr, "niri-powerctl: error: unknown session subcommand \"{}\"", subcommand);
    std::println(stderr, "usage: {} session <get|set> [options]", program);
    return 2;
}

}
