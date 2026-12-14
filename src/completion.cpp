#include "laptop-powerctl/completion.hpp"

#include <string>
#include <vector>

namespace laptop_powerctl {
namespace {

const std::vector<std::string_view>& commands() {
    static const std::vector<std::string_view> list{
        "status",
        "policy",
        "gpu",
        "gpu-run",
        "charge",
        "hook",
        "watch",
        "config",
        "version",
        "completion",
        "help",
    };
    return list;
}

const std::vector<std::string_view>& subcommands() {
    static const std::vector<std::string_view> list{
        "show",
        "on",
        "off",
        "load",
        "unload",
        "pin",
        "run",
        "set",
        "reload",
        "status",
        "path",
        "validate",
        "bash",
        "zsh",
        "help",
    };
    return list;
}

std::string join(const std::vector<std::string_view>& items, std::string_view separator) {
    std::string text;
    for (const auto item : items) {
        if (!text.empty())
            text += separator;
        text += item;
    }
    return text;
}

}

std::expected<std::string, Error> completion(std::string_view shell) {
    if (shell == "bash")
        return std::string{"# bash completion for laptop-powerctl; source it or install it as\n"
                           "# /usr/share/bash-completion/completions/laptop-powerctl\n"} +
               "_laptop_powerctl() {\n"
               "    local cur\n"
               "    cur=\"${COMP_WORDS[COMP_CWORD]}\"\n"
               "    local commands=\"" +
               join(commands(), " ") + "\"\n" + "    local subcommands=\"" +
               join(subcommands(), " ") + "\"\n" +
               "    local options=\"--json --dry-run --source --root --config "
               "--color --version --verbose --quiet --help\"\n" +
               "    if (( COMP_CWORD == 1 )); then\n"
               "        COMPREPLY=( $(compgen -W \"$commands $options\" -- \"$cur\") )\n"
               "        return 0\n"
               "    fi\n"
               "    case ${COMP_WORDS[1]} in\n"
               "        policy)\n"
               "            case ${COMP_WORDS[2]} in\n"
               "                apply) COMPREPLY=( $(compgen -W \"--source --dry-run --json\" "
               "-- \"$cur\") ) ;;\n"
               "                show) COMPREPLY=( $(compgen -W \"--source --json\" -- \"$cur\") ) "
               ";;\n"
               "                *) COMPREPLY=( $(compgen -W \"apply show\" -- \"$cur\") ) ;;\n"
               "            esac ;;\n"
               "        gpu)\n"
               "            if [[ ${COMP_WORDS[2]} == run ]]; then\n"
               "                COMPREPLY=( $(compgen -c -- \"$cur\") )\n"
               "            else\n"
               "                COMPREPLY=( $(compgen -W \"status on off load unload pin run "
               "--json "
               "--dry-run\" "
               "-- \"$cur\") )\n"
               "            fi ;;\n"
               "        charge)\n"
               "            case ${COMP_WORDS[2]} in\n"
               "                show) COMPREPLY=( $(compgen -W \"--json\" -- \"$cur\") ) ;;\n"
               "                set) COMPREPLY=( $(compgen -W \"on off --dry-run --json\" "
               "-- \"$cur\") ) ;;\n"
               "                *) COMPREPLY=( $(compgen -W \"show set --json\" -- \"$cur\") ) "
               ";;\n"
               "            esac ;;\n"
               "        hook) COMPREPLY=( $(compgen -W \"list run ac battery\" -- \"$cur\") ) "
               ";;\n"
               "        watch) COMPREPLY=( $(compgen -W \"status reload --once --json\" -- "
               "\"$cur\") ) ;;\n"
               "        config) COMPREPLY=( $(compgen -W \"show path validate --json\" -- "
               "\"$cur\") ) ;;\n"
               "        completion) COMPREPLY=( $(compgen -W \"bash zsh fish\" -- \"$cur\") ) "
               ";;\n"
               "        help) COMPREPLY=( $(compgen -W \"$commands\" -- \"$cur\") ) ;;\n"
               "        *) COMPREPLY=( $(compgen -W \"$subcommands $options\" -- \"$cur\") ) ;;\n"
               "    esac\n"
               "}\n"
               "complete -F _laptop_powerctl laptop-powerctl lpctl\n";
    if (shell == "zsh")
        return std::string{R"ZSH(#compdef laptop-powerctl lpctl

_laptop_powerctl_commands() {
    local -a commands
    commands=(
        'status:power source, charge, PPD profile and dGPU'
        'policy:show or apply the policy for a source'
        'gpu:inspect or control the discrete GPU'
        'gpu-run:run one command with the discrete GPU'
        'charge:show or set the battery charge limit'
        'hook:list or run the hooks in hooks.d'
        'watch:follow the AC adapter in the foreground'
        'config:inspect the configuration layers'
        'completion:print a shell completion script'
        'version:print the version'
        'help:print help for a command'
    )
    _describe -t commands 'laptop-powerctl command' commands
}

_laptop_powerctl_policy() {
    _arguments -C '1:policy command:->command' '*:: :->args'
    case $state in
        command) _values 'policy command' apply show ;;
        args)
            case $words[1] in
                apply)
                    _arguments '--source=[power source]:source:(ac battery auto)' \
                               '--dry-run[print the actions without applying]' \
                               '--json[print JSON]'
                    ;;
                show)
                    _arguments '--source=[power source]:source:(ac battery auto)' \
                               '--json[print JSON]'
                    ;;
            esac
            ;;
    esac
}

_laptop_powerctl_gpu() {
    _arguments -C '1:gpu command:->command' '*:: :->args'
    case $state in
        command) _values 'gpu command' status on off load unload pin run ;;
        args)
            case $words[1] in
                status) _arguments '--json[print JSON]' ;;
                on|off|load|unload)
                    _arguments '--dry-run[print the actions without applying]' \
                               '--json[print JSON]'
                    ;;
                pin) _values 'pin state' on off ;;
                run)
                    if (( $#words == 2 )); then
                        _alternative 'commands:command:_command_names -e' 'files:file:_files'
                    else
                        _files
                    fi
                    ;;
            esac
            ;;
    esac
}

_laptop_powerctl_charge() {
    _arguments -C '1:charge command:->command' '*:: :->args'
    case $state in
        command) _values 'charge command' show set ;;
        args)
            case $words[1] in
                show) _arguments '--json[print JSON]' ;;
                set)
                    _arguments '1:value:(on off)' \
                               '--dry-run[print the action without applying]' \
                               '--json[print JSON]'
                    ;;
            esac
            ;;
    esac
}

_laptop_powerctl_watch() {
    _arguments -C '1:watch command:->command' '*:: :->args'
    case $state in
        command)
            _values 'watch command' status reload
            _arguments '--once[apply the policy once and exit]'
            ;;
        args)
            case $words[1] in
                status) _arguments '--json[print JSON]' ;;
            esac
            ;;
    esac
}

_laptop_powerctl_config() {
    _arguments -C '1:config command:->command' '*:: :->args'
    case $state in
        command) _values 'config command' show path validate ;;
        args)
            case $words[1] in
                show) _arguments '--json[print JSON]' ;;
            esac
            ;;
    esac
}

_laptop_powerctl_hook() {
    _arguments -C '1:hook command:->command' '*:: :->args'
    case $state in
        command) _values 'hook command' list run ;;
        args)
            case $words[1] in
                run) _values 'hook event' ac battery ;;
            esac
            ;;
    esac
}

local state
typeset -A opt_args
    _arguments -C \
        '(-h --help)'{-h,--help}'[print help]' \
        '--version[print the version]' \
        '(-v --verbose)'{-v,--verbose}'[log informational messages]' \
        '(-q --quiet)'{-q,--quiet}'[suppress warnings and confirmations]' \
        '--root=[sysfs root]:directory:_directories' \
        '*--config=[extra config layer]:file:_files' \
        '--color=[colour mode]:mode:(auto always never)' \
        '1:command:->command' \
        '*:: :->args'
    case $state in
        command) _laptop_powerctl_commands ;;
        args)
            case $words[1] in
                status) _arguments '--json[print JSON]' ;;
                policy) _laptop_powerctl_policy ;;
                gpu) _laptop_powerctl_gpu ;;
                gpu-run)
                    if (( $#words == 2 )); then
                        _alternative 'commands:command:_command_names -e' 'files:file:_files'
                    else
                        _files
                    fi
                    ;;
                charge) _laptop_powerctl_charge ;;
                watch) _laptop_powerctl_watch ;;
                config) _laptop_powerctl_config ;;
                hook) _laptop_powerctl_hook ;;
                completion) _values 'shell' bash zsh fish ;;
                help) _laptop_powerctl_commands ;;
            esac
            ;;
    esac
)ZSH"};
    if (shell == "fish")
        return std::string{R"FISH(# fish completion for laptop-powerctl and its lpctl symlink
set -l laptop_powerctl_commands status policy gpu gpu-run charge hook watch config completion version help

for cmd in laptop-powerctl lpctl
    complete -c $cmd -f

    complete -c $cmd -s h -l help -d 'print help'
    complete -c $cmd -l version -d 'print the version'
    complete -c $cmd -s v -l verbose -d 'log informational messages'
    complete -c $cmd -s q -l quiet -d 'suppress warnings and confirmations'
    complete -c $cmd -l root -r -F -d 'sysfs root'
    complete -c $cmd -l config -r -F -d 'extra config layer'
    complete -c $cmd -l color -r -a 'auto always never' -d 'colour mode'

    complete -c $cmd -n '__fish_use_subcommand' -a status -d 'power source, charge, PPD profile and dGPU'
    complete -c $cmd -n '__fish_use_subcommand' -a policy -d 'show or apply the policy for a source'
    complete -c $cmd -n '__fish_use_subcommand' -a gpu -d 'inspect or control the discrete GPU'
    complete -c $cmd -n '__fish_use_subcommand' -a gpu-run -d 'run one command with the discrete GPU'
    complete -c $cmd -n '__fish_use_subcommand' -a charge -d 'show or set the battery charge limit'
    complete -c $cmd -n '__fish_use_subcommand' -a hook -d 'list or run the hooks in hooks.d'
    complete -c $cmd -n '__fish_use_subcommand' -a watch -d 'follow the AC adapter in the foreground'
    complete -c $cmd -n '__fish_use_subcommand' -a config -d 'inspect the configuration layers'
    complete -c $cmd -n '__fish_use_subcommand' -a completion -d 'print a shell completion script'
    complete -c $cmd -n '__fish_use_subcommand' -a version -d 'print the version'
    complete -c $cmd -n '__fish_use_subcommand' -a help -d 'print help for a command'

    complete -c $cmd -n '__fish_seen_subcommand_from status' -l json -d 'print JSON'

    complete -c $cmd -n '__fish_seen_subcommand_from policy; and not __fish_seen_subcommand_from apply show' -a 'apply show' -d 'policy command'
    complete -c $cmd -n '__fish_seen_subcommand_from policy; and __fish_seen_subcommand_from apply' -l source -r -a 'ac battery auto' -d 'power source'
    complete -c $cmd -n '__fish_seen_subcommand_from policy; and __fish_seen_subcommand_from apply' -l dry-run -d 'print the actions without applying'
    complete -c $cmd -n '__fish_seen_subcommand_from policy; and __fish_seen_subcommand_from apply' -l json -d 'print JSON'
    complete -c $cmd -n '__fish_seen_subcommand_from policy; and __fish_seen_subcommand_from show' -l source -r -a 'ac battery auto' -d 'power source'
    complete -c $cmd -n '__fish_seen_subcommand_from policy; and __fish_seen_subcommand_from show' -l json -d 'print JSON'

    complete -c $cmd -n '__fish_seen_subcommand_from gpu; and not __fish_seen_subcommand_from status on off load unload pin run' -a 'status on off load unload pin run' -d 'gpu command'
    complete -c $cmd -n '__fish_seen_subcommand_from gpu; and __fish_seen_subcommand_from status' -l json -d 'print JSON'
    complete -c $cmd -n '__fish_seen_subcommand_from gpu; and __fish_seen_subcommand_from on off load unload' -l dry-run -d 'print the actions without applying'
    complete -c $cmd -n '__fish_seen_subcommand_from gpu; and __fish_seen_subcommand_from on off load unload' -l json -d 'print JSON'
    complete -c $cmd -n '__fish_seen_subcommand_from gpu; and __fish_seen_subcommand_from pin' -a 'on off' -d 'pin state'
    complete -c $cmd -n '__fish_seen_subcommand_from gpu; and __fish_seen_subcommand_from run' -a '(__fish_complete_command)'
    complete -c $cmd -n '__fish_seen_subcommand_from gpu; and __fish_seen_subcommand_from run' -F
    complete -c $cmd -n '__fish_seen_subcommand_from gpu-run' -a '(__fish_complete_command)'
    complete -c $cmd -n '__fish_seen_subcommand_from gpu-run' -F

    complete -c $cmd -n '__fish_seen_subcommand_from charge; and not __fish_seen_subcommand_from show set' -a 'show set' -d 'charge command'
    complete -c $cmd -n '__fish_seen_subcommand_from charge; and __fish_seen_subcommand_from show' -l json -d 'print JSON'
    complete -c $cmd -n '__fish_seen_subcommand_from charge; and __fish_seen_subcommand_from set' -a 'on off' -d 'conservation mode'
    complete -c $cmd -n '__fish_seen_subcommand_from charge; and __fish_seen_subcommand_from set' -l dry-run -d 'print the action without applying'
    complete -c $cmd -n '__fish_seen_subcommand_from charge; and __fish_seen_subcommand_from set' -l json -d 'print JSON'

    complete -c $cmd -n '__fish_seen_subcommand_from hook; and not __fish_seen_subcommand_from list run' -a 'list run' -d 'hook command'
    complete -c $cmd -n '__fish_seen_subcommand_from hook; and __fish_seen_subcommand_from run' -a 'ac battery' -d 'hook event'

    complete -c $cmd -n '__fish_seen_subcommand_from watch; and not __fish_seen_subcommand_from status reload' -a 'status reload' -d 'watch command'
    complete -c $cmd -n '__fish_seen_subcommand_from watch; and not __fish_seen_subcommand_from status reload' -l once -d 'apply the policy once and exit'
    complete -c $cmd -n '__fish_seen_subcommand_from watch; and __fish_seen_subcommand_from status' -l json -d 'print JSON'

    complete -c $cmd -n '__fish_seen_subcommand_from config; and not __fish_seen_subcommand_from show path validate' -a 'show path validate' -d 'config command'
    complete -c $cmd -n '__fish_seen_subcommand_from config; and __fish_seen_subcommand_from show' -l json -d 'print JSON'

    complete -c $cmd -n '__fish_seen_subcommand_from completion' -a 'bash zsh fish' -d 'shell'
    complete -c $cmd -n '__fish_seen_subcommand_from help' -a "$laptop_powerctl_commands" -d 'command'
end
)FISH"};
    return std::unexpected(Error::Unsupported);
}

}
