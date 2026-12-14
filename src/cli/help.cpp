#include "laptop-powerctl/cli.hpp"

#include <print>
#include <string>
#include <vector>

namespace laptop_powerctl::cli {

const std::vector<CommandHelp>& commandTable() {
    static const std::vector<CommandHelp> table{
        {
            .name = "status",
            .synopsis = "status [--json]",
            .description = "Print the power source, battery charge, active PPD profile and "
                           "discrete GPU state.",
            .examples = {"laptop-powerctl status", "laptop-powerctl status --json | jq .profile"},
        },
        {
            .name = "policy",
            .synopsis = "policy apply [--source auto|ac|battery] [--dry-run]\n"
                        "policy show [--json]",
            .description = "A policy is the whole set of settings for one power source: the PPD "
                           "profile, sysfs power knobs, the state of the discrete GPU, the "
                           "backlight level from AC_BRIGHTNESS and BATTERY_BRIGHTNESS (BACKLIGHT "
                           "picks the device) and the hooks from hooks.d. policy show prints the "
                           "resolved set and policy apply applies it now. A profile changed by "
                           "hand is kept until the power source changes.",
            .examples =
                {
                    "laptop-powerctl policy show",
                    "laptop-powerctl policy apply --source battery --dry-run",
                },
        },
        {
            .name = "gpu",
            .synopsis = "gpu status [--json] | gpu on|off [--dry-run] |\n"
                        "gpu load|unload [--dry-run] | gpu pin on|off | gpu run <command>",
            .description =
                "Inspect and control the discrete GPU. Power and modules are separate: gpu on "
                "and gpu off cut or restore power with the method resolved from GPU_OFF_METHOD "
                "(runtime PM, ACPI _OFF/_ON, or nothing), while gpu load and gpu unload only "
                "load or unload the NVIDIA modules. gpu pin on only prevents a later power-off, "
                "it does not power the GPU on, and it does not expire, so remove it with gpu pin "
                "off when the job is done; gpu run powers the device on, pins it for one command "
                "and releases it afterwards, returning the command exit status unchanged. "
                "Powering off is refused with exit code 3 while the GPU is pinned or a process "
                "holds its device nodes.",
            .examples =
                {
                    "laptop-powerctl gpu status",
                    "laptop-powerctl gpu off --dry-run",
                    "laptop-powerctl gpu pin on",
                    "laptop-powerctl gpu run ./train --epochs 3",
                },
        },
        {
            .name = "charge",
            .synopsis = "charge [--json]\n"
                        "charge set <percent|on|off> [--dry-run] [--json]",
            .description =
                "Read or set the battery care settings. Both are global, not per source: "
                "CHARGE_LIMIT is keep, which leaves the firmware threshold alone, or a percent "
                "from 1 to 100 written to charge_control_end_threshold, and CONSERVATION_MODE is "
                "auto, on or off for the Lenovo/ideapad conservation_mode attribute, which sets a "
                "fixed EC limit instead of a percentage. Not every laptop exposes either. charge "
                "shows the start threshold when the firmware has one; charge set writes through "
                "laptop-powerctl-helper, and policy apply enforces the configured values when "
                "they are not keep or auto, otherwise it leaves the firmware value alone.",
            .examples =
                {
                    "laptop-powerctl charge",
                    "laptop-powerctl charge set 80",
                    "laptop-powerctl charge set on",
                    "laptop-powerctl charge --json",
                },
        },
        {
            .name = "hook",
            .synopsis = "hook list\n"
                        "hook run ac|battery",
            .description =
                "Hooks are executable files in ~/.config/laptop-powerctl/hooks.d, run after the "
                "built-in settings for the resolved source. A hook is executed directly, without "
                "a shell, with LAPTOP_POWERCTL_EVENT, LAPTOP_POWERCTL_PROFILE and "
                "LAPTOP_POWERCTL_GPU in the environment. hook list shows every entry and its "
                "state; hook run runs the hooks now for one event.",
            .examples = {"laptop-powerctl hook list", "laptop-powerctl hook run battery"},
        },
        {
            .name = "watch",
            .synopsis = "watch [--once]\n"
                        "watch status\n"
                        "watch reload",
            .description =
                "Follow the AC adapter and apply the policy on every change. Only one instance may "
                "run. "
                "watch status reports whether the daemon is running; watch reload signals it so it "
                "re-applies without a restart.",
            .examples = {"laptop-powerctl watch", "laptop-powerctl watch reload"},
        },
        {
            .name = "config",
            .synopsis = "config show [--json] | config path | config validate",
            .description =
                "Inspect the configuration layers: /etc/laptop-powerctl.conf, then "
                "~/.config/laptop-powerctl/config, "
                "then every --config file. Later layers win; config show prints the origin of each "
                "value, config validate fails on unknown keys or invalid values.",
            .examples = {"laptop-powerctl config show", "laptop-powerctl config validate"},
        },
        {
            .name = "completion",
            .synopsis = "completion bash|zsh|fish",
            .description =
                "Print a completion script for laptop-powerctl and its lpctl symlink. Bash: source "
                "it for this shell with `source <(laptop-powerctl completion bash)`, or install it "
                "as /usr/share/bash-completion/completions/laptop-powerctl and enable "
                "bash-completion in the shell. Zsh: save it as a file named _laptop-powerctl in a "
                "directory listed in fpath. Fish: save it as "
                "~/.config/fish/completions/laptop-powerctl.fish or let install.sh put it in "
                "/usr/share/fish/vendor_completions.d. install.sh performs the system-wide "
                "installation.",
            .examples =
                {
                    "source <(laptop-powerctl completion bash)",
                    "laptop-powerctl completion zsh > ~/.zsh/completions/_laptop-powerctl",
                    "laptop-powerctl completion fish > "
                    "~/.config/fish/completions/laptop-powerctl.fish",
                },
        },
        {
            .name = "version",
            .synopsis = "version",
            .description = "Print the version. The same value is available as --version.",
            .examples = {"laptop-powerctl version"},
        },
        {
            .name = "help",
            .synopsis = "help [command]",
            .description = "Print usage, or the help of one command.",
            .examples = {"laptop-powerctl help", "laptop-powerctl help policy"},
        },
    };
    return table;
}

const CommandHelp* findCommand(std::string_view name) {
    if (name == "gpu-run")
        name = "gpu";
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
        const auto word = text.substr(
            start, end == std::string_view::npos ? std::string_view::npos : end - start);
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
    printWrapped(
        stream,
        "laptop-powerctl keeps the machine in a state that matches its power source. A policy "
        "bundles every setting for a source; the other groups change one aspect at a "
        "time, outside the policy.",
        78);
    std::println(stream, "");
    std::println(stream, "examples:");
    std::println(stream, "  laptop-powerctl status");
    std::println(stream, "  laptop-powerctl policy apply --source battery --dry-run");
    std::println(stream, "  laptop-powerctl gpu run ./train --epochs 3");
    std::println(stream, "");
    std::println(stream, "commands:");
    std::println(stream, "  status [--json]              power source, charge, PPD profile, dGPU");
    std::println(stream, "  policy apply [--source <ac|battery|auto>] [--dry-run]");
    std::println(stream, "  policy show [--json]         resolved policy for the current source");
    std::println(stream, "  gpu status [--json]          vendor, method, runtime state, pin, busy");
    std::println(stream, "  gpu on|off [--dry-run]       power the discrete GPU on or off");
    std::println(stream, "  gpu load|unload [--dry-run]  load or unload the NVIDIA modules");
    std::println(stream, "  gpu pin on|off               prevent the dGPU from being powered off");
    std::println(stream,
                 "  gpu run <command> [args...]  run one command with the dGPU (alias: gpu-run)");
    std::println(stream, "  charge [--json]              battery charge limit and conservation");
    std::println(stream,
                 "  charge set <percent|on|off>   set the threshold or the conservation mode");
    std::println(stream, "  hook list                    hooks.d entries and their state");
    std::println(stream, "  hook run <ac|battery>        run the hooks now for one event");
    std::println(stream, "  watch [--once]               follow AC/battery in the foreground");
    std::println(stream, "  watch status                 report whether the daemon is running");
    std::println(stream, "  watch reload                 ask the running daemon to re-apply");
    std::println(stream, "  config show [--json]         effective configuration with origins");
    std::println(stream, "  config path                  where configuration is read from");
    std::println(stream, "  config validate              fail on unknown keys or invalid values");
    std::println(stream,
                 "  completion <bash|zsh|fish>   completion script for laptop-powerctl/lpctl");
    std::println(stream, "  version                      print version");
    std::println(stream, "  help [command]               print help");
    std::println(stream, "");
    std::println(stream, "options:");
    std::println(stream, "  --root <dir>      sysfs root (default: /sys)");
    std::println(stream, "  --config <file>   extra config layer, applied last");
    std::println(stream, "  --color <mode>    auto, always or never (default: auto)");
    std::println(stream, "  -v, --verbose     log info messages to stderr");
    std::println(stream,
                 "  -q, --quiet       suppress warnings and confirmations, never errors or JSON");
    std::println(stream, "  --version         print the version");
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

}
