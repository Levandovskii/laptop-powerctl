#include "niri-powerctl/cli.hpp"

#include "niri-powerctl/color.hpp"
#include "niri-powerctl/gpu.hpp"

#include <format>
#include <print>

namespace niri_powerctl::cli {
namespace {

struct GpuOptions {
    bool json{false};
    bool dryRun{false};
    std::string_view pinAction;
};

int parseGpuOptions(std::span<const std::string_view> arguments,
                    std::string_view subcommand,
                    GpuOptions& options) {
    for (std::size_t index = 1; index < arguments.size(); ++index) {
        const std::string_view current = arguments[index];
        if (current == "--json") {
            options.json = true;
        } else if (current == "--dry-run") {
            options.dryRun = true;
        } else if (subcommand == "pin") {
            options.pinAction = current;
        } else {
            std::println(stderr, "niri-powerctl: error: unknown argument \"{}\"", current);
            return 2;
        }
    }
    return 0;
}

std::string stateText(const niri_powerctl::GpuPaths& paths,
                      const niri_powerctl::GpuDevice& device) {
    if (device.vendor == niri_powerctl::GpuVendor::None)
        return "none";
    if (device.vendor == niri_powerctl::GpuVendor::Nvidia)
        return std::string{niri_powerctl::gpuStateName(niri_powerctl::gpuStateOf(paths))};
    return device.runtimeStatus.empty() ? "unknown" : device.runtimeStatus;
}

void printGpuJson(const niri_powerctl::GpuPaths& paths) {
    const auto device = niri_powerctl::gpuDetect(paths);
    std::string pids;
    for (const auto pid : niri_powerctl::gpuBusyPids(paths)) {
        if (!pids.empty())
            pids += ',';
        pids += std::to_string(pid);
    }
    std::println(
        R"({{"state":"{}","vendor":"{}","mode":"{}","runtime":"{}","pinned":{},"busy":[{}]}})",
        stateText(paths, device),
        niri_powerctl::gpuVendorName(device.vendor),
        niri_powerctl::gpuModeName(device.mode),
        device.runtimeStatus,
        niri_powerctl::gpuPinned(paths),
        pids);
}

void printGpuHuman(const niri_powerctl::GpuPaths& paths) {
    const auto device = niri_powerctl::gpuDetect(paths);
    const std::string state = stateText(paths, device);
    const bool idle = state == "unloaded" || state == "suspended" || state == "none";
    std::println("state: {} {}",
                 idle ? niri_powerctl::markerOff() : niri_powerctl::markerOn(),
                 niri_powerctl::paintOut(
                     state, idle ? niri_powerctl::COLOR_GREEN : niri_powerctl::COLOR_YELLOW));
    std::println("vendor: {}", niri_powerctl::gpuVendorName(device.vendor));
    std::println("mode: {}", niri_powerctl::gpuModeName(device.mode));
    if (!device.runtimeStatus.empty())
        std::println("runtime: {}", device.runtimeStatus);
    const bool pinned = niri_powerctl::gpuPinned(paths);
    std::println(
        "pinned: {}",
        niri_powerctl::paintOut(pinned ? "yes" : "no",
                                pinned ? niri_powerctl::COLOR_YELLOW : niri_powerctl::COLOR_DIM));
    const auto busy = niri_powerctl::gpuBusyPids(paths);
    if (busy.empty()) {
        std::println("busy: 0");
    } else {
        std::println("busy: {}",
                     niri_powerctl::paintOut(std::format("{} pids {}", busy.size(), busy.front()),
                                             niri_powerctl::COLOR_YELLOW));
    }
}

int gpuStatus(const niri_powerctl::GpuPaths& paths, bool json) {
    if (json)
        printGpuJson(paths);
    else
        printGpuHuman(paths);
    return 0;
}

int gpuPower(const niri_powerctl::GpuPaths& paths, std::string_view action, bool dryRun) {
    const bool load = action == "on";
    const auto result =
        load ? niri_powerctl::gpuLoad(paths, dryRun) : niri_powerctl::gpuUnload(paths, dryRun);
    if (!result)
        return reportError(result.error(),
                           load ? "cannot load the dGPU" : "cannot unload the dGPU");
    return 0;
}

int gpuPin(const niri_powerctl::GpuPaths& paths,
           std::string_view action,
           std::string_view program) {
    if (action != "on" && action != "off") {
        std::println(stderr, "usage: {} gpu pin <on|off>", program);
        return 2;
    }
    const auto result = niri_powerctl::gpuPinWrite(paths, action == "on");
    if (!result)
        return reportError(result.error(), "cannot update the pin file");
    return 0;
}

int gpuRunCommand(const niri_powerctl::GpuPaths& paths,
                  std::span<const std::string_view> arguments) {
    std::vector<std::string> command;
    command.reserve(arguments.size());
    for (std::size_t index = 1; index < arguments.size(); ++index)
        command.emplace_back(arguments[index]);
    const auto result = niri_powerctl::gpuRun(paths, command);
    if (!result)
        return reportError(result.error(), "gpu run failed");
    return *result;
}

}

int commandGpu(const Globals& globals,
               std::span<const std::string_view> arguments,
               std::string_view program) {
    if (arguments.empty()) {
        std::println(stderr, "niri-powerctl: error: missing gpu subcommand");
        std::println(stderr, "usage: {} gpu <status|on|off|pin|run> [options]", program);
        return 2;
    }
    const std::string_view subcommand = arguments.front();
    niri_powerctl::GpuPaths paths = niri_powerctl::gpuPathsDefault();
    paths.sysfsRoot = globals.sysfsRoot;

    if (subcommand == "run")
        return gpuRunCommand(paths, arguments);

    GpuOptions options;
    if (const int code = parseGpuOptions(arguments, subcommand, options); code != 0)
        return code;
    if (subcommand == "status")
        return gpuStatus(paths, options.json);
    if (subcommand == "on" || subcommand == "off")
        return gpuPower(paths, subcommand, options.dryRun);
    if (subcommand == "pin") {
        if (options.dryRun) {
            std::println(stderr, "niri-powerctl: error: --dry-run is not supported for gpu pin");
            std::println(stderr, "usage: {} gpu pin <on|off>", program);
            return 2;
        }
        return gpuPin(paths, options.pinAction, program);
    }
    std::println(stderr, "niri-powerctl: error: unknown gpu subcommand \"{}\"", subcommand);
    return 2;
}

}
