#include "laptop-powerctl/cli.hpp"

#include "laptop-powerctl/color.hpp"
#include "laptop-powerctl/gpu.hpp"
#include "laptop-powerctl/json.hpp"
#include "laptop-powerctl/log.hpp"
#include "laptop-powerctl/pm.hpp"
#include "laptop-powerctl/sysfs.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <vector>

namespace laptop_powerctl::cli {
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
        if (subcommand == "pin") {
            if (options.pinAction.empty() && (current == "on" || current == "off")) {
                options.pinAction = current;
            } else {
                std::println(stderr, "laptop-powerctl: error: unknown argument \"{}\"", current);
                return 2;
            }
        } else if (current == "--json") {
            options.json = true;
        } else if (current == "--dry-run" && subcommand != "status") {
            options.dryRun = true;
        } else {
            std::println(stderr, "laptop-powerctl: error: unknown argument \"{}\"", current);
            return 2;
        }
    }
    return 0;
}

std::string stateText(const laptop_powerctl::GpuPaths& paths,
                      const laptop_powerctl::GpuDevice& device) {
    if (device.vendor == laptop_powerctl::GpuVendor::None)
        return "none";
    if (device.vendor == laptop_powerctl::GpuVendor::Nvidia)
        return std::string{laptop_powerctl::gpuStateName(laptop_powerctl::gpuStateOf(paths))};
    return device.runtimeStatus.empty() ? "unknown" : device.runtimeStatus;
}

std::string functionsJson(const laptop_powerctl::GpuDevice& device) {
    std::string text;
    for (const auto& function : device.functions) {
        if (!text.empty())
            text += ',';
        text += std::format("\"{}\"", laptop_powerctl::jsonEscape(function.filename().string()));
    }
    return text;
}

std::string powerStateJson(laptop_powerctl::GpuPowerState state) {
    std::string name{laptop_powerctl::gpuPowerStateName(state)};
    std::ranges::transform(name, name.begin(), [](char symbol) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(symbol)));
    });
    return name;
}

std::string drawJson(const laptop_powerctl::GpuDraw& draw) {
    return draw.watts ? std::format("{:.1f}", *draw.watts) : "null";
}

std::optional<std::string> processName(const laptop_powerctl::GpuPaths& paths, pid_t pid) {
    const auto text = laptop_powerctl::readSysfs(paths.procRoot, std::to_string(pid) + "/comm");
    if (!text || text->empty())
        return std::nullopt;
    return *text;
}

std::vector<pid_t> sortedPids(const std::vector<pid_t>& busy) {
    auto sorted = busy;
    std::ranges::sort(sorted);
    return sorted;
}

std::string busyJson(const laptop_powerctl::GpuPaths& paths, const std::vector<pid_t>& busy) {
    std::string entries;
    for (const auto pid : sortedPids(busy)) {
        if (!entries.empty())
            entries += ',';
        entries += std::format(R"({{"pid":{},"name":)", pid);
        if (const auto name = processName(paths, pid))
            entries += std::format("\"{}\"", laptop_powerctl::jsonEscape(*name));
        else
            entries += "null";
        entries += '}';
    }
    return entries;
}

void printGpuJson(const laptop_powerctl::GpuPaths& paths,
                  const laptop_powerctl::GpuDevice& device,
                  const std::vector<pid_t>& busy,
                  const laptop_powerctl::GpuReadiness& readiness,
                  const std::optional<laptop_powerctl::StuckModule>& stuck,
                  std::size_t staleNodes) {
    std::println(
        R"({{"state":"{}","vendor":"{}","method":"{}","runtime":"{}","pinned":{},"busy":[{}],)"
        R"("stale_nodes":{},"power_state":"{}","draw_w":{},"acpi_path":"{}","functions":[{}],)"
        R"("safe_to_off":{},"reason":"{}","stuck_module":"{}"}})",
        stateText(paths, device),
        laptop_powerctl::gpuVendorName(device.vendor),
        laptop_powerctl::gpuMethodName(readiness.method),
        device.runtimeStatus,
        laptop_powerctl::gpuPinned(paths),
        busyJson(paths, busy),
        staleNodes > 0,
        powerStateJson(device.power),
        drawJson(laptop_powerctl::gpuDrawOf(paths)),
        laptop_powerctl::jsonEscape(device.acpiPath),
        functionsJson(device),
        readiness.safeToOff,
        laptop_powerctl::jsonEscape(readiness.reason),
        stuck ? laptop_powerctl::jsonEscape(stuck->name) : "");
}

std::string lowerCase(std::string_view text) {
    std::string result{text};
    std::ranges::transform(result, result.begin(), [](char symbol) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(symbol)));
    });
    return result;
}

void printGpuBusy(const laptop_powerctl::GpuPaths& paths, const std::vector<pid_t>& busy) {
    if (busy.empty()) {
        std::println("busy: no");
        return;
    }
    std::println("busy: {}", laptop_powerctl::paintOut("yes", laptop_powerctl::COLOR_YELLOW));
    const auto sorted = sortedPids(busy);
    for (std::size_t index = 0; index < sorted.size(); ++index) {
        const bool last = index + 1 == sorted.size();
        const auto name = processName(paths, sorted[index]);
        if (name)
            std::println("  {} pid {}: {}", last ? "└──" : "├──", sorted[index], *name);
        else
            std::println("  {} pid {}", last ? "└──" : "├──", sorted[index]);
    }
}

void printGpuHuman(const laptop_powerctl::GpuPaths& paths,
                   const laptop_powerctl::GpuDevice& device,
                   const std::vector<pid_t>& busy,
                   const laptop_powerctl::GpuReadiness& readiness,
                   const std::optional<laptop_powerctl::StuckModule>& stuck,
                   std::size_t staleNodes) {
    const std::string state = stateText(paths, device);
    const bool idle = state == "unloaded" || state == "suspended" || state == "none";
    std::println("driver: {} {}",
                 idle ? laptop_powerctl::markerOff() : laptop_powerctl::markerOn(),
                 laptop_powerctl::paintOut(
                     state, idle ? laptop_powerctl::COLOR_GREEN : laptop_powerctl::COLOR_YELLOW));
    std::println("vendor: {}", laptop_powerctl::gpuVendorName(device.vendor));
    std::println("method: {}", laptop_powerctl::gpuMethodName(readiness.method));
    if (!device.pciPath.empty()) {
        std::println("state: {}", laptop_powerctl::gpuPowerStateName(device.power));
        const auto draw = laptop_powerctl::gpuDrawOf(paths);
        std::println("power: {}",
                     laptop_powerctl::paintOut(laptop_powerctl::gpuPowerText(draw, device.power),
                                               draw.moduleLoaded ? laptop_powerctl::COLOR_YELLOW
                                                                 : laptop_powerctl::COLOR_GREEN));
    }
    const bool pinned = laptop_powerctl::gpuPinned(paths);
    std::println("pinned: {}",
                 laptop_powerctl::paintOut(pinned ? "yes" : "no",
                                           pinned ? laptop_powerctl::COLOR_YELLOW
                                                  : laptop_powerctl::COLOR_DIM));
    printGpuBusy(paths, busy);
    if (staleNodes > 0)
        std::println(
            "stale nodes: {}",
            laptop_powerctl::paintOut(std::to_string(staleNodes), laptop_powerctl::COLOR_YELLOW));
    if (stuck) {
        std::println("stuck: {}", laptop_powerctl::paintOut("yes", laptop_powerctl::COLOR_YELLOW));
        std::println("  └── {}: {}", stuck->name, lowerCase(stuck->state));
    }
}

int gpuStatus(const laptop_powerctl::GpuPaths& paths,
              const laptop_powerctl::Config& config,
              bool json) {
    const auto detected = laptop_powerctl::gpuDetect(paths);
    if (!detected && detected.error() != laptop_powerctl::Error::NotFound) {
        return reportError(
            detected.error(),
            std::format("cannot detect the dGPU: {}", laptop_powerctl::describe(detected.error())));
    }
    const laptop_powerctl::GpuDevice device = detected ? *detected : laptop_powerctl::GpuDevice{};
    const auto busy = laptop_powerctl::gpuBusyPids(paths);
    if (!busy)
        return reportError(busy.error(), "cannot scan the processes that use the dGPU");
    const auto readiness = laptop_powerctl::gpuReadiness(paths, config, device, *busy);
    const auto stuck = laptop_powerctl::gpuStuckModule(paths);
    const auto staleNodes = laptop_powerctl::staleNvidiaNodes(paths);
    if (json)
        printGpuJson(paths, device, *busy, readiness, stuck, staleNodes);
    else
        printGpuHuman(paths, device, *busy, readiness, stuck, staleNodes);
    return 0;
}

int reportNoDiscreteGpu(const laptop_powerctl::GpuPaths& paths,
                        const laptop_powerctl::Config& config,
                        bool json) {
    if (json)
        return gpuStatus(paths, config, true);
    if (!laptop_powerctl::quiet())
        std::println("no discrete GPU");
    return 0;
}

bool gpuCanShortcutPower(const laptop_powerctl::GpuPaths& paths,
                         const laptop_powerctl::GpuDevice& device,
                         laptop_powerctl::GpuOffMethod method,
                         bool powerOn,
                         bool dryRun) {
    const auto driverState = laptop_powerctl::gpuStateOf(paths);
    const bool settled = method == laptop_powerctl::GpuOffMethod::RuntimePm ||
                         (powerOn ? driverState == laptop_powerctl::GpuState::Loaded
                                  : driverState == laptop_powerctl::GpuState::Unloaded);
    const auto target =
        powerOn ? laptop_powerctl::GpuPowerState::D0 : laptop_powerctl::GpuPowerState::D3cold;
    bool shortcut = !dryRun && device.power == target && settled &&
                    method != laptop_powerctl::GpuOffMethod::None &&
                    !laptop_powerctl::gpuPinned(paths);
    if (shortcut && !powerOn) {
        const auto busy = laptop_powerctl::gpuBusyPids(paths);
        shortcut = busy && busy->empty();
    }
    return shortcut;
}

int reportGpuPowerShortcut(const laptop_powerctl::GpuPaths& paths,
                           const laptop_powerctl::Config& config,
                           bool powerOn,
                           bool json) {
    if (powerOn && laptop_powerctl::gpuOffRecordExists(paths)) {
        const auto cleared = laptop_powerctl::gpuOffRecordClearViaHelper(paths);
        if (!cleared)
            laptop_powerctl::logWarn("cannot clear the gpu off record: {}",
                                     laptop_powerctl::describe(cleared.error()));
    }
    if (json)
        std::println("{}", gpuStateJson(paths.sysfsRoot, config));
    else if (!laptop_powerctl::quiet())
        std::println("dGPU is already {}", powerOn ? "on (D0)" : "off (D3cold)");
    return 0;
}

int gpuPower(const laptop_powerctl::GpuPaths& paths,
             const laptop_powerctl::Config& config,
             std::string_view action,
             bool dryRun,
             bool json) {
    const bool powerOn = action == "on";
    const auto detected = laptop_powerctl::gpuDetect(paths);
    if (!detected) {
        if (detected.error() != laptop_powerctl::Error::NotFound)
            return reportError(detected.error(), "cannot detect the dGPU");
        return reportNoDiscreteGpu(paths, config, json);
    }
    laptop_powerctl::GpuOffMethod method{laptop_powerctl::GpuOffMethod::None};
    if (const auto resolved = laptop_powerctl::gpuResolveMethod(paths, config))
        method = *resolved;
    if (gpuCanShortcutPower(paths, *detected, method, powerOn, dryRun))
        return reportGpuPowerShortcut(paths, config, powerOn, json);
    const auto result = powerOn ? laptop_powerctl::gpuLoad(paths, config, dryRun)
                                : laptop_powerctl::gpuUnload(paths, config, dryRun);
    if (!result)
        return reportError(result.error(),
                           powerOn ? "cannot power on the dGPU" : "cannot power off the dGPU");
    if (json) {
        std::println("{}", gpuStateJson(paths.sysfsRoot, config));
        return 0;
    }
    if (laptop_powerctl::quiet())
        return 0;
    const auto after = laptop_powerctl::gpuDetect(paths);
    const auto power = after ? after->power : laptop_powerctl::GpuPowerState::Unknown;
    std::println("dGPU {}: {} (method {})",
                 powerOn ? "on" : "off",
                 laptop_powerctl::gpuPowerStateName(power),
                 laptop_powerctl::gpuMethodName(method));
    return 0;
}

int gpuModules(const laptop_powerctl::GpuPaths& paths,
               const laptop_powerctl::Config& config,
               std::string_view action,
               bool dryRun,
               bool json) {
    const auto detected = laptop_powerctl::gpuDetect(paths);
    if (!detected) {
        if (detected.error() != laptop_powerctl::Error::NotFound)
            return reportError(detected.error(), "cannot detect the dGPU");
        return reportNoDiscreteGpu(paths, config, json);
    }
    const bool load = action == "load";
    if (detected->vendor != laptop_powerctl::GpuVendor::Nvidia) {
        if (json)
            return gpuStatus(paths, config, true);
        if (!laptop_powerctl::quiet())
            std::println("gpu load and gpu unload manage NVIDIA modules only");
        return 0;
    }
    const bool already =
        load ? laptop_powerctl::gpuStateOf(paths) == laptop_powerctl::GpuState::Loaded
             : laptop_powerctl::gpuStateOf(paths) == laptop_powerctl::GpuState::Unloaded;
    if (!dryRun && already) {
        if (json)
            std::println("{}", gpuStateJson(paths.sysfsRoot, config));
        else if (!laptop_powerctl::quiet())
            std::println("modules already {}", load ? "loaded" : "unloaded");
        return 0;
    }
    const auto result = load ? laptop_powerctl::gpuLoadModules(paths, dryRun)
                             : laptop_powerctl::gpuUnloadModules(paths, dryRun);
    if (!result)
        return reportError(result.error(),
                           load ? "cannot load the dGPU modules"
                                : "cannot unload the dGPU modules");
    if (json)
        std::println("{}", gpuStateJson(paths.sysfsRoot, config));
    else if (!laptop_powerctl::quiet())
        std::println("modules {}", load ? "loaded" : "unloaded");
    return 0;
}

int gpuPin(const laptop_powerctl::GpuPaths& paths,
           std::string_view action,
           std::string_view program) {
    if (action != "on" && action != "off") {
        std::println(stderr, "usage: {} gpu pin on|off", program);
        return 2;
    }
    const auto detected = laptop_powerctl::gpuDetect(paths);
    if (!detected) {
        if (detected.error() != laptop_powerctl::Error::NotFound)
            return reportError(detected.error(), "cannot detect the dGPU");
        if (action == "off") {
            const auto result = laptop_powerctl::gpuPinWrite(paths, false);
            if (!result)
                return reportError(result.error(), "cannot update the pin file");
        }
        if (!laptop_powerctl::quiet())
            std::println("no discrete GPU");
        return 0;
    }
    if (detected->vendor == laptop_powerctl::GpuVendor::None) {
        if (action == "off") {
            const auto result = laptop_powerctl::gpuPinWrite(paths, false);
            if (!result)
                return reportError(result.error(), "cannot update the pin file");
        }
        if (!laptop_powerctl::quiet())
            std::println("no supported discrete GPU");
        return 0;
    }
    const auto result = laptop_powerctl::gpuPinWrite(paths, action == "on");
    if (!result)
        return reportError(result.error(), "cannot update the pin file");
    return 0;
}

int gpuRunCommand(const laptop_powerctl::GpuPaths& paths,
                  const laptop_powerctl::Config& config,
                  std::span<const std::string_view> arguments) {
    std::vector<std::string> command;
    command.reserve(arguments.size());
    for (std::size_t index = 1; index < arguments.size(); ++index)
        command.emplace_back(arguments[index]);
    const auto result = laptop_powerctl::gpuRun(paths, config, command);
    if (!result)
        return reportError(result.error(), "gpu run failed");
    return *result;
}

}

std::string gpuStateJson(const std::filesystem::path& sysfsRoot, const Config& config) {
    laptop_powerctl::GpuPaths paths = laptop_powerctl::gpuPathsDefault();
    paths.sysfsRoot = sysfsRoot;
    const auto detected = laptop_powerctl::gpuDetect(paths);
    const laptop_powerctl::GpuDevice device = detected ? *detected : laptop_powerctl::GpuDevice{};
    laptop_powerctl::GpuOffMethod method{laptop_powerctl::GpuOffMethod::None};
    if (const auto resolved = laptop_powerctl::gpuResolveMethod(paths, config))
        method = *resolved;
    return std::format(R"({{"state":"{}","power":"{}","method":"{}"}})",
                       stateText(paths, device),
                       powerStateJson(device.power),
                       laptop_powerctl::gpuMethodName(method));
}

int commandGpu(const Globals& globals,
               const Config& config,
               std::span<const std::string_view> arguments,
               std::string_view program) {
    if (arguments.empty()) {
        std::println(stderr, "laptop-powerctl: error: missing gpu subcommand");
        std::println(
            stderr, "usage: {} gpu <status|on|off|load|unload|pin|run> [options]", program);
        return 2;
    }
    const std::string_view subcommand = arguments.front();
    laptop_powerctl::GpuPaths paths = laptop_powerctl::gpuPathsDefault();
    paths.sysfsRoot = globals.sysfsRoot;

    if (subcommand == "run")
        return gpuRunCommand(paths, config, arguments);

    GpuOptions options;
    if (const int code = parseGpuOptions(arguments, subcommand, options); code != 0)
        return code;
    setPlanToStderr(options.dryRun && options.json);
    if (subcommand == "status")
        return gpuStatus(paths, config, options.json);
    if (subcommand == "on" || subcommand == "off")
        return gpuPower(paths, config, subcommand, options.dryRun, options.json);
    if (subcommand == "load" || subcommand == "unload")
        return gpuModules(paths, config, subcommand, options.dryRun, options.json);
    if (subcommand == "pin")
        return gpuPin(paths, options.pinAction, program);
    std::println(stderr, "laptop-powerctl: error: unknown gpu subcommand \"{}\"", subcommand);
    return 2;
}

}
