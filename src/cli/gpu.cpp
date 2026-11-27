#include "powerctl/cli.hpp"

#include "powerctl/color.hpp"
#include "powerctl/gpu.hpp"

#include <format>
#include <print>

namespace powerctl::cli {

int commandGpu(const Globals& globals, std::span<const std::string_view> arguments,
               std::string_view program) {
    if (arguments.empty()) {
        std::println(stderr, "powerctl: error: missing gpu subcommand");
        std::println(stderr, "usage: {} gpu <status|on|off|pin|run> [options]", program);
        return 2;
    }
    const std::string_view subcommand = arguments.front();
    powerctl::GpuPaths paths = powerctl::gpuPathsDefault();
    paths.sysfsRoot = globals.sysfsRoot;

    if (subcommand == "run") {
        std::vector<std::string> command;
        for (std::size_t index = 1; index < arguments.size(); ++index)
            command.emplace_back(arguments[index]);
        const auto result = powerctl::gpuRun(paths, command);
        if (!result)
            return reportError(result.error(), "gpu run failed");
        return *result;
    }

    bool json{false};
    bool dryRun{false};
    std::string_view pinAction;
    for (std::size_t index = 1; index < arguments.size(); ++index) {
        const std::string_view current = arguments[index];
        if (current == "--json") {
            json = true;
        } else if (current == "--dry-run") {
            dryRun = true;
        } else if (subcommand == "pin") {
            pinAction = current;
        } else {
            std::println(stderr, "powerctl: error: unknown argument \"{}\"", current);
            return 2;
        }
    }

    if (subcommand == "status") {
        const auto state = powerctl::gpuStateOf(paths);
        const auto busy = powerctl::gpuBusyPids(paths);
        const bool pinned = powerctl::gpuPinned(paths);
        if (json) {
            std::string pids;
            for (const auto pid : busy) {
                if (!pids.empty())
                    pids += ',';
                pids += std::to_string(pid);
            }
            std::println(R"({{"state":"{}","pinned":{},"busy":[{}]}})",
                         powerctl::gpuStateName(state),
                         pinned,
                         pids);
            return 0;
        }
        const auto stateColor = state == powerctl::GpuState::Unloaded ? powerctl::COLOR_GREEN
                                                                      : powerctl::COLOR_YELLOW;
        const auto stateMark = state == powerctl::GpuState::Unloaded ? powerctl::markerOff()
                                                                     : powerctl::markerOn();
        std::println("state: {} {}", stateMark,
                     powerctl::paintOut(powerctl::gpuStateName(state), stateColor));
        std::println("pinned: {}", powerctl::paintOut(pinned ? "yes" : "no",
                                                       pinned ? powerctl::COLOR_YELLOW
                                                              : powerctl::COLOR_DIM));
        if (busy.empty())
            std::println("busy: 0");
        else
            std::println("busy: {}", powerctl::paintOut(
                                        std::format("{} pids {}", busy.size(), busy.front()),
                                        powerctl::COLOR_YELLOW));
        return 0;
    }
    if (subcommand == "on" || subcommand == "off") {
        const auto result = subcommand == "on" ? powerctl::gpuLoad(paths, dryRun)
                                               : powerctl::gpuUnload(paths, dryRun);
        if (!result)
            return reportError(result.error(), subcommand == "on" ? "cannot load the dGPU"
                                                                  : "cannot unload the dGPU");
        return 0;
    }
    if (subcommand == "pin") {
        if (pinAction != "on" && pinAction != "off") {
            std::println(stderr, "usage: {} gpu pin <on|off>", program);
            return 2;
        }
        const auto result = powerctl::gpuPinWrite(paths, pinAction == "on");
        if (!result)
            return reportError(result.error(), "cannot update the pin file");
        return 0;
    }
    std::println(stderr, "powerctl: error: unknown gpu subcommand \"{}\"", subcommand);
    return 2;
}


}
