#include "npowerctl/cli.hpp"

#include "npowerctl/color.hpp"
#include "npowerctl/gpu.hpp"

#include <format>
#include <print>

namespace npowerctl::cli {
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
            std::println(stderr, "npowerctl: error: unknown argument \"{}\"", current);
            return 2;
        }
    }
    return 0;
}

void printGpuJson(const npowerctl::GpuPaths& paths, npowerctl::GpuState state) {
    std::string pids;
    for (const auto pid : npowerctl::gpuBusyPids(paths)) {
        if (!pids.empty())
            pids += ',';
        pids += std::to_string(pid);
    }
    std::println(R"({{"state":"{}","pinned":{},"busy":[{}]}})",
                 npowerctl::gpuStateName(state),
                 npowerctl::gpuPinned(paths),
                 pids);
}

void printGpuHuman(const npowerctl::GpuPaths& paths, npowerctl::GpuState state) {
    const bool unloaded = state == npowerctl::GpuState::Unloaded;
    std::println("state: {} {}",
                 unloaded ? npowerctl::markerOff() : npowerctl::markerOn(),
                 npowerctl::paintOut(npowerctl::gpuStateName(state),
                                     unloaded ? npowerctl::COLOR_GREEN : npowerctl::COLOR_YELLOW));
    const bool pinned = npowerctl::gpuPinned(paths);
    std::println("pinned: {}",
                 npowerctl::paintOut(pinned ? "yes" : "no",
                                     pinned ? npowerctl::COLOR_YELLOW : npowerctl::COLOR_DIM));
    const auto busy = npowerctl::gpuBusyPids(paths);
    if (busy.empty())
        std::println("busy: 0");
    else
        std::println("busy: {}",
                     npowerctl::paintOut(std::format("{} pids {}", busy.size(), busy.front()),
                                         npowerctl::COLOR_YELLOW));
}

int gpuStatus(const npowerctl::GpuPaths& paths, bool json) {
    const auto state = npowerctl::gpuStateOf(paths);
    if (json)
        printGpuJson(paths, state);
    else
        printGpuHuman(paths, state);
    return 0;
}

int gpuPower(const npowerctl::GpuPaths& paths, std::string_view action, bool dryRun) {
    const bool load = action == "on";
    const auto result =
        load ? npowerctl::gpuLoad(paths, dryRun) : npowerctl::gpuUnload(paths, dryRun);
    if (!result)
        return reportError(result.error(),
                           load ? "cannot load the dGPU" : "cannot unload the dGPU");
    return 0;
}

int gpuPin(const npowerctl::GpuPaths& paths, std::string_view action, std::string_view program) {
    if (action != "on" && action != "off") {
        std::println(stderr, "usage: {} gpu pin <on|off>", program);
        return 2;
    }
    const auto result = npowerctl::gpuPinWrite(paths, action == "on");
    if (!result)
        return reportError(result.error(), "cannot update the pin file");
    return 0;
}

int gpuRunCommand(const npowerctl::GpuPaths& paths, std::span<const std::string_view> arguments) {
    std::vector<std::string> command;
    command.reserve(arguments.size());
    for (std::size_t index = 1; index < arguments.size(); ++index)
        command.emplace_back(arguments[index]);
    const auto result = npowerctl::gpuRun(paths, command);
    if (!result)
        return reportError(result.error(), "gpu run failed");
    return *result;
}

} // namespace

int commandGpu(const Globals& globals,
               std::span<const std::string_view> arguments,
               std::string_view program) {
    if (arguments.empty()) {
        std::println(stderr, "npowerctl: error: missing gpu subcommand");
        std::println(stderr, "usage: {} gpu <status|on|off|pin|run> [options]", program);
        return 2;
    }
    const std::string_view subcommand = arguments.front();
    npowerctl::GpuPaths paths = npowerctl::gpuPathsDefault();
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
    if (subcommand == "pin")
        return gpuPin(paths, options.pinAction, program);
    std::println(stderr, "npowerctl: error: unknown gpu subcommand \"{}\"", subcommand);
    return 2;
}

} // namespace npowerctl::cli
