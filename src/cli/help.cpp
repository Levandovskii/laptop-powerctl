#include "niri-powerctl/cli.hpp"

#include <print>
#include <string>
#include <vector>

namespace niri_powerctl::cli {

const std::vector<CommandHelp>& commandTable() {
    static const std::vector<CommandHelp> table{
        {
            .name = "status",
            .synopsis = "status [--json]",
            .description = "Print the power source, battery charge, active PPD profile, "
                           "discrete GPU state and "
                           "the niri output mode.",
            .examples = {"niri-powerctl status", "niri-powerctl status --json | jq .profile"},
        },
        {
            .name = "policy",
            .synopsis = "policy apply [--source auto|ac|battery] [--dry-run]\n"
                        "policy show [--json]",
            .description = "A policy is the whole set of settings for one power source: the PPD "
                           "profile, output "
                           "mode and VRR, sysfs power knobs, and unloading the discrete GPU in an "
                           "eco session. "
                           "policy show prints the resolved set, policy apply applies it now. A "
                           "profile changed "
                           "by "
                           "hand is kept until the power source changes.",
            .examples =
                {
                    "niri-powerctl policy show",
                    "niri-powerctl policy apply --source battery --dry-run",
                },
        },
        {
            .name = "display",
            .synopsis = "display get [--json]\n"
                        "display set [--refresh hz] [--vrr on|off] [--dry-run]",
            .description = "Read or change the output mode and variable refresh rate directly. "
                           "This bypasses the "
                           "policy: the next power source change puts the mode back.",
            .examples = {"niri-powerctl display get", "niri-powerctl display set --refresh 60"},
        },
        {
            .name = "session",
            .synopsis = "session get [--json]\n"
                        "session set eco|normal|auto",
            .description =
                "Choose the niri session mode by rewriting the power-mode.kdl include. eco makes "
                "the compositor ignore the discrete GPU, which allows niri-powerctl to unload it; "
                "normal restores PRIME offload; auto picks eco on battery. The DRM nodes are "
                "detected by PCI vendor and the GPU is loaded first when they are missing. The "
                "change needs a relogin and does not change the CPU profile.",
            .examples = {"niri-powerctl session get", "niri-powerctl session set eco"},
        },
        {
            .name = "gpu",
            .synopsis =
                "gpu status [--json] | gpu on|off [--dry-run] | gpu pin on|off | gpu run <command>",
            .description =
                "Inspect and control the discrete GPU. The power mode is chosen per device: "
                "runtime PM when the firmware supports D3cold, otherwise unloading the NVIDIA "
                "modules. gpu on and gpu off act immediately; gpu pin on only prevents a later "
                "unload, it does not power the GPU on, and it does not expire, so remove it with "
                "gpu pin off when the job is done; gpu run loads the device, pins it for one "
                "command and releases it afterwards, returning the command exit status "
                "unchanged. Unloading is refused with exit code 3 while the GPU is pinned or a "
                "process holds its device nodes.",
            .examples =
                {
                    "niri-powerctl gpu status",
                    "niri-powerctl gpu pin on",
                    "niri-powerctl gpu run ./train --epochs 3",
                },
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
            .examples = {"niri-powerctl watch", "niri-powerctl watch reload"},
        },
        {
            .name = "config",
            .synopsis = "config show [--json] | config path | config validate",
            .description =
                "Inspect the configuration layers: /etc/niri-powerctl.conf, then "
                "~/.config/niri-powerctl/config, "
                "then every --config file. Later layers win; config show prints the origin of each "
                "value, config validate fails on unknown keys or invalid values.",
            .examples = {"niri-powerctl config show", "niri-powerctl config validate"},
        },
        {
            .name = "completion",
            .synopsis = "completion bash|zsh|fish",
            .description =
                "Print a completion script for niri-powerctl and its npctl symlink. Bash: source "
                "it for this shell with `source <(niri-powerctl completion bash)`, or install it "
                "as /usr/share/bash-completion/completions/niri-powerctl and enable "
                "bash-completion in the shell. Zsh: save it as a file named _niri-powerctl in a "
                "directory listed in fpath. Fish: save it as "
                "~/.config/fish/completions/niri-powerctl.fish or let install.sh put it in "
                "/usr/share/fish/vendor_completions.d. install.sh performs the system-wide "
                "installation.",
            .examples =
                {
                    "source <(niri-powerctl completion bash)",
                    "niri-powerctl completion zsh > ~/.zsh/completions/_niri-powerctl",
                    "niri-powerctl completion fish > ~/.config/fish/completions/niri-powerctl.fish",
                },
        },
        {
            .name = "version",
            .synopsis = "version",
            .description = "Print the version. The same value is available as --version.",
            .examples = {"niri-powerctl version"},
        },
        {
            .name = "help",
            .synopsis = "help [command]",
            .description = "Print usage, or the help of one command.",
            .examples = {"niri-powerctl help", "niri-powerctl help policy"},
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
        "niri-powerctl keeps the machine in a state that matches its power source. A policy "
        "bundles every setting for a source; the other groups change one aspect at a "
        "time, outside the policy.",
        78);
    std::println(stream, "");
    std::println(stream, "examples:");
    std::println(stream, "  niri-powerctl status");
    std::println(stream, "  niri-powerctl policy apply --source battery --dry-run");
    std::println(stream, "  niri-powerctl gpu run ./train --epochs 3");
    std::println(stream, "");
    std::println(stream, "commands:");
    std::println(stream, "  status [--json]              power source, charge, PPD profile, dGPU");
    std::println(stream, "  policy apply [--source <ac|battery|auto>] [--dry-run]");
    std::println(stream, "  policy show [--json]         resolved policy for the current source");
    std::println(stream, "  display get [--json]         current output mode and VRR");
    std::println(stream, "  display set [--refresh <hz>] [--vrr <on|off>] [--dry-run]");
    std::println(stream, "  session get [--json]         niri session mode");
    std::println(stream, "  session set <eco|normal|auto>");
    std::println(stream,
                 "  gpu status [--json]          vendor, power mode, runtime state, pin, busy");
    std::println(stream, "  gpu on|off [--dry-run]       power the discrete GPU on or off");
    std::println(stream, "  gpu pin <on|off>             prevent the dGPU from being powered off");
    std::println(stream,
                 "  gpu run <command> [args...]  run one command with the dGPU (alias: gpu-run)");
    std::println(stream, "  watch [--once]               follow AC/battery in the foreground");
    std::println(stream, "  watch status                 report whether the daemon is running");
    std::println(stream, "  watch reload                 ask the running daemon to re-apply");
    std::println(stream, "  config show [--json]         effective configuration with origins");
    std::println(stream, "  config path                  where configuration is read from");
    std::println(stream, "  config validate              fail on unknown keys or invalid values");
    std::println(stream,
                 "  completion <bash|zsh|fish>   completion script for niri-powerctl/npctl");
    std::println(stream, "  version                      print version");
    std::println(stream, "  help [command]               print help");
    std::println(stream, "");
    std::println(stream, "options:");
    std::println(stream, "  --root <dir>      sysfs root (default: /sys)");
    std::println(stream, "  --config <file>   extra config layer, applied last");
    std::println(stream, "  --color <mode>    auto, always or never (default: auto)");
    std::println(stream, "  --verbose         log info messages to stderr");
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
