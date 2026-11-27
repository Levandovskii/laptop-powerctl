#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

#include "powerctl/completion.hpp"
#include "powerctl/color.hpp"
#include "powerctl/config.hpp"
#include "powerctl/display.hpp"
#include "powerctl/gpu.hpp"
#include "powerctl/error.hpp"
#include "powerctl/json.hpp"
#include "powerctl/log.hpp"
#include "powerctl/niri.hpp"
#include "powerctl/power.hpp"
#include "powerctl/session.hpp"
#include "powerctl/status.hpp"
#include "powerctl/version.hpp"
#include "powerctl/watch.hpp"

namespace {



struct Globals {
    std::filesystem::path sysfsRoot{"/sys"};
    std::vector<std::filesystem::path> layers;
    bool verbose{false};
};

struct CommandHelp {
    std::string_view name;
    std::string_view synopsis;
    std::string_view description;
    std::vector<std::string_view> examples;
};

const std::vector<CommandHelp>& commandTable() {
    static const std::vector<CommandHelp> table{
        {"status",
         "status [--json]",
         "Print the power source, battery charge, active PPD profile, NVIDIA module state and "
         "the niri output mode.",
         {"powerctl status", "powerctl status --json | jq .profile"}},
        {"policy",
         "policy apply [--source auto|ac|battery] [--dry-run]\n"
         "policy show [--json]",
         "A policy is the whole set of settings for one power source: the PPD profile, output "
         "mode and VRR, sysfs power knobs, and unloading the discrete GPU in an eco session. "
         "policy show prints the resolved set, policy apply applies it now. A profile changed by "
         "hand is kept until the power source changes.",
         {"powerctl policy show", "powerctl policy apply --source battery --dry-run"}},
        {"display",
         "display get [--json]\n"
         "display set [--refresh hz] [--vrr on|off] [--dry-run]",
         "Read or change the output mode and variable refresh rate directly. This bypasses the "
         "policy: the next power source change puts the mode back.",
         {"powerctl display get", "powerctl display set --refresh 60"}},
        {"session",
         "session get [--json]\n"
         "session set eco|normal|auto",
         "Choose the niri session mode by rewriting the power-mode.kdl include. eco makes the "
         "compositor ignore the discrete GPU, which allows powerctl to unload it; normal restores "
         "PRIME offload; auto picks eco on battery. The change needs a relogin and does not "
         "change the CPU profile.",
         {"powerctl session get", "powerctl session set eco"}},
        {"gpu",
         "gpu status [--json] | gpu on|off [--dry-run] | gpu pin on|off | gpu run <command>",
         "Inspect and control the NVIDIA stack. gpu run loads the modules, pins them for the "
         "duration of one command and unloads afterwards. Unloading is refused with exit code 3 "
         "while the GPU is pinned or a process holds /dev/nvidia*.",
         {"powerctl gpu status", "powerctl gpu run ./train --epochs 3"}},
        {"watch",
         "watch [--once]\n"
         "watch status\n"
         "watch reload",
         "Follow the AC adapter and apply the policy on every change. Only one instance may run. "
         "watch status reports whether the daemon is running; watch reload signals it so it "
         "re-applies without a restart.",
         {"powerctl watch", "powerctl watch reload"}},
        {"config",
         "config show [--json] | config path | config validate",
         "Inspect the configuration layers: /etc/powerctl.conf, then ~/.config/powerctl/config, "
         "then every --config file. Later layers win; config show prints the origin of each "
         "value, config validate fails on unknown keys.",
         {"powerctl config show", "powerctl config validate"}},
        {"completion", "completion bash|zsh", "Print a shell completion script.",
         {"powerctl completion zsh > ~/.zsh/completions/_powerctl"}},
        {"version", "version", "Print the version.", {"powerctl version"}},
        {"help", "help [command]", "Print usage, or the help of one command.",
         {"powerctl help", "powerctl help policy"}},
    };
    return table;
}

const CommandHelp* findCommand(std::string_view name) {
    for (const auto& entry : commandTable()) {
        if (entry.name == name)
            return &entry;
    }
    return nullptr;
}

void printWrapped(std::FILE* stream, std::string_view text, std::size_t width) {
    std::size_t column{0};
    std::size_t start{0};
    while (start <= text.size()) {
        const auto end = text.find(' ', start);
        const auto word = text.substr(start, end == std::string_view::npos
                                                 ? std::string_view::npos
                                                 : end - start);
        if (!word.empty()) {
            if (column != 0 && column + 1 + word.size() > width) {
                std::println(stream, "");
                column = 0;
            }
            if (column != 0) {
                std::print(stream, " ");
                ++column;
            }
            std::print(stream, "{}", word);
            column += word.size();
        }
        if (end == std::string_view::npos)
            break;
        start = end + 1;
    }
    std::println(stream, "");
}

void printCommandHelp(std::FILE* stream, std::string_view command) {
    const auto* entry = findCommand(command);
    if (entry == nullptr)
        return;
    std::println(stream, "{}", entry->synopsis);
    std::println(stream, "");
    printWrapped(stream, entry->description, 78);
    if (!entry->examples.empty()) {
        std::println(stream, "");
        std::println(stream, "examples:");
        for (const auto example : entry->examples)
            std::println(stream, "  {}", example);
    }
}

void printUsage(std::FILE* stream, std::string_view program) {
    std::println(stream, "usage: {} [OPTIONS] <command> [arguments]", program);
    std::println(stream, "");
    printWrapped(stream,
                 "powerctl keeps the machine in a state that matches its power source. A policy "
                 "bundles every setting for a source; the other groups change one aspect at a "
                 "time, outside the policy.",
                 78);
    std::println(stream, "");
    std::println(stream, "commands:");
    std::println(stream, "  status [--json]              power source, charge, PPD profile, dGPU");
    std::println(stream, "  policy apply [--source <ac|battery|auto>] [--dry-run]");
    std::println(stream, "  policy show [--json]         resolved policy for the current source");
    std::println(stream, "  display get [--json]         current output mode and VRR");
    std::println(stream, "  display set [--refresh <hz>] [--vrr <on|off>] [--dry-run]");
    std::println(stream, "  session get [--json]         niri session mode");
    std::println(stream, "  session set <eco|normal|auto>");
    std::println(stream, "  gpu status [--json]          modules, pin and processes holding /dev/nvidia*");
    std::println(stream, "  gpu on|off [--dry-run]       load or unload the nvidia stack");
    std::println(stream, "  gpu pin <on|off>             keep the dGPU loaded while a job runs");
    std::println(stream, "  gpu run <command> [args...]  load, run, unload (alias: gpu-run)");
    std::println(stream, "  watch [--once]               follow AC/battery in the foreground");
    std::println(stream, "  watch status                 report whether the daemon is running");
    std::println(stream, "  watch reload                 ask the running daemon to re-apply");
    std::println(stream, "  config show [--json]         effective configuration with origins");
    std::println(stream, "  config path                  where configuration is read from");
    std::println(stream, "  config validate              fail on unknown keys");
    std::println(stream, "  completion <bash|zsh>        shell completion script");
    std::println(stream, "  version                      print version");
    std::println(stream, "  help [command]               print help");
    std::println(stream, "");
    std::println(stream, "options:");
    std::println(stream, "  --root <dir>      sysfs root (default: /sys)");
    std::println(stream, "  --config <file>   extra config layer, applied last");
    std::println(stream, "  --color <mode>    auto, always or never (default: auto)");
    std::println(stream, "  --verbose         log info messages to stderr");
    std::println(stream, "  -h, --help        print this help");
    std::println(stream, "");
    std::println(stream, "Run '{} help <command>' for the details of one command.", program);
}

void printShortUsage(std::FILE* stream, std::string_view program) {
    std::println(stream, "usage: {} [OPTIONS] <command> [arguments]", program);
}

void printHint(std::FILE* stream, std::string_view program) {
    std::println(stream, "Run '{} --help' for details.", program);
}

std::optional<std::string_view> suggestCommand(std::string_view name) {
    static constexpr std::string_view COMMANDS[] = {"status", "policy", "display", "session",
                                                    "gpu",    "watch",  "config",  "version",
                                                    "completion", "help"};
    auto distance = [](std::string_view left, std::string_view right) {
        std::vector<std::size_t> previous(right.size() + 1);
        std::vector<std::size_t> current(right.size() + 1);
        for (std::size_t index = 0; index <= right.size(); ++index)
            previous[index] = index;
        for (std::size_t row = 1; row <= left.size(); ++row) {
            current[0] = row;
            for (std::size_t column = 1; column <= right.size(); ++column) {
                const std::size_t cost = left[row - 1] == right[column - 1] ? 0 : 1;
                current[column] = std::min({previous[column] + 1, current[column - 1] + 1,
                                            previous[column - 1] + cost});
            }
            previous = current;
        }
        return previous[right.size()];
    };
    std::optional<std::string_view> best;
    std::size_t bestDistance{3};
    for (const auto candidate : COMMANDS) {
        const auto value = distance(name, candidate);
        if (value < bestDistance) {
            bestDistance = value;
            best = candidate;
        }
    }
    return best;
}

int exitCodeFor(powerctl::Error error) {
    switch (error) {
        case powerctl::Error::Usage:
            return 2;
        case powerctl::Error::Busy:
            return 3;
        default:
            return 1;
    }
}

int reportError(powerctl::Error error, std::string_view message) {
    std::println(stderr, "{}", powerctl::paintErr(
                                   std::format("powerctl: error: {}", message), powerctl::COLOR_RED));
    return exitCodeFor(error);
}

std::expected<powerctl::PowerSource, powerctl::Error> parseSource(std::string_view name,
                                                                 const Globals& globals) {
    if (name.empty() || name == "auto")
        return powerctl::powerSourceOf(globals.sysfsRoot);
    if (name == "ac")
        return powerctl::PowerSource::Ac;
    if (name == "battery")
        return powerctl::PowerSource::Battery;
    return std::unexpected(powerctl::Error::Usage);
}

int commandPolicy(const Globals& globals, const powerctl::Config& config,
                  std::span<const std::string_view> arguments, std::string_view program) {
    if (arguments.empty()) {
        std::println(stderr, "powerctl: error: missing policy subcommand");
        std::println(stderr, "usage: {} policy <apply|show> [options]", program);
        return 2;
    }
    const std::string_view subcommand = arguments.front();
    bool json{false};
    bool dryRun{false};
    std::string_view sourceName{"auto"};
    for (std::size_t index = 1; index < arguments.size(); ++index) {
        const std::string_view current = arguments[index];
        if (current == "--json") {
            json = true;
        } else if (current == "--dry-run") {
            dryRun = true;
        } else if (current == "--source" && index + 1 < arguments.size()) {
            sourceName = arguments[++index];
        } else {
            std::println(stderr, "powerctl: error: unknown argument \"{}\"", current);
            std::println(stderr, "usage: {} policy {} [options]", program, subcommand);
            return 2;
        }
    }
    if (subcommand == "apply" || subcommand == "show") {
        const auto source = parseSource(sourceName, globals);
        if (!source)
            return reportError(source.error(), "invalid power source");
        if (subcommand == "show") {
            powerctl::printPolicy(config, *source, json);
            return 0;
        }
        const auto result = powerctl::applyPolicy(config, globals.sysfsRoot, *source, dryRun);
        if (!result)
            return reportError(result.error(), "cannot apply the policy");
        return 0;
    }
    std::println(stderr, "powerctl: error: unknown policy subcommand \"{}\"", subcommand);
    std::println(stderr, "usage: {} policy <apply|show> [options]", program);
    return 2;
}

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
            if (value == "on")
                vrr = true;
            else if (value == "off")
                vrr = false;
            else {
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

int commandSession(const Globals& globals, const powerctl::Config& config,
                   std::span<const std::string_view> arguments, std::string_view program) {
    if (arguments.empty()) {
        std::println(stderr, "powerctl: error: missing session subcommand");
        std::println(stderr, "usage: {} session <get|set> [options]", program);
        return 2;
    }
    const std::string_view subcommand = arguments.front();
    const auto include = powerctl::sessionIncludePath();
    if (include.empty())
        return reportError(powerctl::Error::NotFound, "cannot resolve the niri config path");
    if (subcommand == "get") {
        bool json{false};
        for (std::size_t index = 1; index < arguments.size(); ++index) {
            if (arguments[index] == "--json")
                json = true;
            else {
                std::println(stderr, "powerctl: error: unknown argument \"{}\"", arguments[index]);
                return 2;
            }
        }
        const bool eco = powerctl::sessionIsEco(include);
        if (json)
            std::println("{{\"mode\":\"{}\",\"include\":\"{}\"}}", eco ? "eco" : "normal",
                         powerctl::jsonEscape(include.string()));
        else
            std::println("mode: {} {} (affects the dGPU only; the profile follows the power source)",
                         eco ? powerctl::markerOn() : powerctl::markerOff(),
                         powerctl::paintOut(eco ? "eco" : "normal",
                                            eco ? powerctl::COLOR_GREEN : powerctl::COLOR_DIM));
        return 0;
    }
    if (subcommand == "set") {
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
    std::println(stderr, "powerctl: error: unknown session subcommand \"{}\"", subcommand);
    std::println(stderr, "usage: {} session <get|set> [options]", program);
    return 2;
}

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
        if (current == "--json")
            json = true;
        else if (current == "--dry-run")
            dryRun = true;
        else if (subcommand == "pin")
            pinAction = current;
        else {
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
            std::println("{{\"state\":\"{}\",\"pinned\":{},\"busy\":[{}]}}",
                         powerctl::gpuStateName(state), pinned, pids);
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

int commandConfig(const powerctl::Config& config, std::span<const std::string_view> arguments,
                  std::string_view program) {
    if (arguments.empty()) {
        std::println(stderr, "powerctl: error: missing config subcommand");
        std::println(stderr, "usage: {} config <show|path|validate> [options]", program);
        return 2;
    }
    const std::string_view subcommand = arguments.front();
    bool json{false};
    for (std::size_t index = 1; index < arguments.size(); ++index) {
        if (arguments[index] == "--json")
            json = true;
        else {
            std::println(stderr, "powerctl: error: unknown argument \"{}\"", arguments[index]);
            return 2;
        }
    }
    if (subcommand == "show") {
        if (json) {
            std::string body;
            for (const auto& [key, value] : powerctl::configValues(config)) {
                if (!body.empty())
                    body += ',';
                body += std::format("\"{}\":{{\"value\":\"{}\",\"origin\":\"{}\"}}", key,
                                    powerctl::jsonEscape(value),
                                    powerctl::jsonEscape(powerctl::configOrigin(config, key)));
            }
            std::println("{{{}}}", body);
            return 0;
        }
        for (const auto& [key, value] : powerctl::configValues(config))
            std::println("{} = {}  [{}]", key, value, powerctl::configOrigin(config, key));
        return 0;
    }
    if (subcommand == "path") {
        std::println("system: {}", powerctl::systemConfigPath().string());
        std::println("user: {}", powerctl::userConfigPath().string());
        return 0;
    }
    if (subcommand == "validate") {
        if (config.unknownKeys.empty() && config.invalidKeys.empty()) {
            std::println("configuration is valid");
            return 0;
        }
        for (const auto& key : config.unknownKeys)
            std::println(stderr, "powerctl: error: unknown configuration key \"{}\"", key);
        for (const auto& key : config.invalidKeys)
            std::println(stderr, "powerctl: error: invalid value for \"{}\"", key);
        return 2;
    }
    std::println(stderr, "powerctl: error: unknown config subcommand \"{}\"", subcommand);
    return 2;
}

int commandCompletion(std::span<const std::string_view> arguments, std::string_view program) {
    if (arguments.size() != 1) {
        std::println(stderr, "usage: {} completion <bash|zsh>", program);
        return 2;
    }
    const auto script = powerctl::completion(arguments.front());
    if (!script) {
        std::println(stderr, "powerctl: error: unsupported shell \"{}\"", arguments.front());
        return 2;
    }
    std::print("{}", *script);
    return 0;
}

int commandWatch(const Globals& globals, const powerctl::Config& config,
                 std::span<const std::string_view> arguments, std::string_view program) {
    if (!arguments.empty() && arguments.front() == "status") {
        if (arguments.size() > 1) {
            std::println(stderr, "usage: {} watch status", program);
            return 2;
        }
        if (const auto pid = powerctl::watchRunning(powerctl::watchLockPath()))
            std::println("running: {} pid {}", powerctl::markerOn(),
                         powerctl::paintOut(std::to_string(*pid), powerctl::COLOR_GREEN));
        else
            std::println("running: {} no", powerctl::markerOff());
        return 0;
    }
    bool once{false};
    for (const auto& current : arguments) {
        if (current == "--once") {
            once = true;
        } else if (current == "reload") {
            const auto result = powerctl::watchReload(powerctl::watchLockPath());
            if (!result) {
                if (result.error() == powerctl::Error::NotFound)
                    return reportError(result.error(), "no running watch instance");
                return reportError(result.error(), "cannot signal the watch instance");
            }
            return 0;
        } else {
            std::println(stderr, "powerctl: error: unknown argument \"{}\"", current);
            std::println(stderr, "usage: {} watch [--once] | watch reload", program);
            return 2;
        }
    }
    const auto result = powerctl::runWatch(config, globals.sysfsRoot, once);
    if (!result) {
        if (result.error() == powerctl::Error::Busy)
            return reportError(result.error(), "another watch instance is already running");
        return reportError(result.error(), "watch failed");
    }
    return 0;
}

}

int main(int argc, char** argv) {
    Globals globals;
    std::optional<powerctl::ColorMode> colorOption;
    globals.layers = {powerctl::systemConfigPath(), powerctl::userConfigPath()};

    int index = 1;
    while (index < argc) {
        const std::string_view current{argv[index]};
        if (current == "--root" && index + 1 < argc) {
            globals.sysfsRoot = argv[++index];
            ++index;
        } else if (current == "--config" && index + 1 < argc) {
            globals.layers.emplace_back(argv[++index]);
            ++index;
        } else if (current.starts_with("--color=")) {
            const auto mode =
                powerctl::parseColorMode(current.substr(std::string_view{"--color="}.size()));
            if (!mode) {
                std::println(stderr, "powerctl: error: --color expects auto, always or never");
                return 2;
            }
            colorOption = *mode;
            ++index;
        } else if (current == "--color" && index + 1 < argc) {
            const auto mode = powerctl::parseColorMode(argv[index + 1]);
            if (!mode) {
                std::println(stderr, "powerctl: error: --color expects auto, always or never");
                return 2;
            }
            colorOption = *mode;
            index += 2;
        } else if (current == "--verbose") {
            globals.verbose = true;
            powerctl::setVerbose(true);
            ++index;
        } else if (current == "-h" || current == "--help") {
            printUsage(stdout, argv[0]);
            return 0;
        } else if (current.starts_with('-')) {
            std::println(stderr, "powerctl: error: unknown option \"{}\"", current);
            printShortUsage(stderr, argv[0]);
            printHint(stderr, argv[0]);
            return 2;
        } else {
            break;
        }
    }

    if (index >= argc) {
        printShortUsage(stderr, argv[0]);
        printHint(stderr, argv[0]);
        return 2;
    }

    std::string_view command{argv[index++]};
    std::vector<std::string_view> arguments;
    const bool passThrough = command == "gpu-run" || (command == "gpu" && index < argc &&
                                                      std::string_view{argv[index]} == "run");
    while (index < argc) {
        const std::string_view current{argv[index++]};
        if (current == "--verbose") {
            powerctl::setVerbose(true);
            continue;
        }
        if (current.starts_with("--color=")) {
            const auto mode = powerctl::parseColorMode(current.substr(std::string_view{"--color="}.size()));
            if (!mode) {
                std::println(stderr, "powerctl: error: --color expects auto, always or never");
                return 2;
            }
            colorOption = *mode;
            continue;
        }
        arguments.emplace_back(current);
    }

    if (!passThrough) {
        for (const auto argument : arguments) {
            if (argument == "-h" || argument == "--help") {
                if (findCommand(command) != nullptr)
                    printCommandHelp(stdout, command);
                else
                    printUsage(stdout, argv[0]);
                return 0;
            }
        }
    }

    if (command == "help") {
        if (arguments.empty()) {
            printUsage(stdout, argv[0]);
            return 0;
        }
        if (findCommand(arguments.front()) != nullptr) {
            printCommandHelp(stdout, arguments.front());
            return 0;
        }
        std::println(stderr, "powerctl: error: unknown command \"{}\"", arguments.front());
        printShortUsage(stderr, argv[0]);
        return 2;
    }

    if (command == "version") {
        std::println("powerctl {}", POWERCTL_VERSION);
        return 0;
    }

    const auto config = powerctl::loadConfig(globals.layers);
    if (!config)
        return reportError(config.error(), "cannot read the configuration");

    const auto colorMode = colorOption.value_or(
        powerctl::parseColorMode(config->color).value_or(powerctl::ColorMode::Auto));
    powerctl::initColor(colorMode, isatty(STDOUT_FILENO) != 0, isatty(STDERR_FILENO) != 0);

    if (command == "status") {
        bool json{false};
        for (const auto& current : arguments) {
            if (current == "--json")
                json = true;
            else {
                std::println(stderr, "powerctl: error: unknown argument \"{}\"", current);
                std::println(stderr, "usage: {} status [--json]", argv[0]);
                return 2;
            }
        }
        const auto result = powerctl::printStatus(*config, globals.sysfsRoot, json);
        return result ? 0 : 1;
    }

    if (command == "policy")
        return commandPolicy(globals, *config, arguments, argv[0]);

    if (command == "display")
        return commandDisplay(globals, *config, arguments, argv[0]);

    if (command == "session")
        return commandSession(globals, *config, arguments, argv[0]);

    if (command == "config")
        return commandConfig(*config, arguments, argv[0]);

    if (command == "completion")
        return commandCompletion(arguments, argv[0]);

    if (command == "gpu")
        return commandGpu(globals, arguments, argv[0]);

    if (command == "gpu-run") {
        std::vector<std::string> child;
        for (const auto& argument : arguments)
            child.emplace_back(argument);
        powerctl::GpuPaths paths = powerctl::gpuPathsDefault();
        paths.sysfsRoot = globals.sysfsRoot;
        const auto result = powerctl::gpuRun(paths, child);
        if (!result)
            return reportError(result.error(), "gpu-run failed");
        return *result;
    }

    if (command == "watch")
        return commandWatch(globals, *config, arguments, argv[0]);

    std::println(stderr, "powerctl: error: unknown command \"{}\"", command);
    if (const auto suggestion = suggestCommand(command))
        std::println(stderr, "Did you mean \"{}\"?", *suggestion);
    printShortUsage(stderr, argv[0]);
    printHint(stderr, argv[0]);
    return 2;
}
