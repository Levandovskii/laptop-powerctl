#include "niri-powerctl/completion.hpp"

#include <string>
#include <vector>

namespace niri_powerctl {
namespace {

const std::vector<std::string_view>& commands() {
    static const std::vector<std::string_view> list{
        "status",
        "policy",
        "display",
        "session",
        "gpu",
        "gpu-run",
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
        "get",
        "set",
        "on",
        "off",
        "pin",
        "run",
        "reload",
        "status",
        "eco",
        "normal",
        "auto",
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
        return std::string{"# bash completion for niri-powerctl; source it or install it as\n"
                           "# /usr/share/bash-completion/completions/niri-powerctl\n"} +
               "_niri_powerctl() {\n"
               "    local cur\n"
               "    cur=\"${COMP_WORDS[COMP_CWORD]}\"\n"
               "    local commands=\"" +
               join(commands(), " ") + "\"\n" + "    local subcommands=\"" +
               join(subcommands(), " ") + "\"\n" +
               "    local options=\"--json --dry-run --source --refresh --vrr --root --config "
               "--color --version --verbose --help\"\n" +
               "    if (( COMP_CWORD == 1 )); then\n"
               "        COMPREPLY=( $(compgen -W \"$commands $options\" -- \"$cur\") )\n"
               "        return 0\n"
               "    fi\n"
               "    case ${COMP_WORDS[1]} in\n"
               "        policy) COMPREPLY=( $(compgen -W \"apply show $options\" -- \"$cur\") ) "
               ";;\n"
               "        display) COMPREPLY=( $(compgen -W \"get set --refresh --vrr --json "
               "--dry-run\" -- \"$cur\") ) ;;\n"
               "        session) COMPREPLY=( $(compgen -W \"get set eco normal auto --json\" -- "
               "\"$cur\") ) ;;\n"
               "        gpu)\n"
               "            if [[ ${COMP_WORDS[2]} == run ]]; then\n"
               "                COMPREPLY=( $(compgen -c -- \"$cur\") )\n"
               "            else\n"
               "                COMPREPLY=( $(compgen -W \"status on off pin run --json "
               "--dry-run\" "
               "-- \"$cur\") )\n"
               "            fi ;;\n"
               "        watch) COMPREPLY=( $(compgen -W \"status reload --once\" -- \"$cur\") ) "
               ";;\n"
               "        config) COMPREPLY=( $(compgen -W \"show path validate --json\" -- "
               "\"$cur\") ) ;;\n"
               "        completion) COMPREPLY=( $(compgen -W \"bash zsh\" -- \"$cur\") ) ;;\n"
               "        help) COMPREPLY=( $(compgen -W \"$commands\" -- \"$cur\") ) ;;\n"
               "        *) COMPREPLY=( $(compgen -W \"$subcommands $options\" -- \"$cur\") ) ;;\n"
               "    esac\n"
               "}\n"
               "complete -F _niri_powerctl niri-powerctl npctl\n";
    if (shell == "zsh")
        return std::string{R"ZSH(#compdef niri-powerctl npctl

_niri_powerctl_commands() {
    local -a commands
    commands=(
        'status:power source, charge, PPD profile and dGPU'
        'policy:show or apply the policy for a source'
        'display:read or change the output mode'
        'session:choose the niri eco or normal session'
        'gpu:inspect or control the discrete GPU'
        'gpu-run:run one command with the discrete GPU'
        'watch:follow the AC adapter in the foreground'
        'config:inspect the configuration layers'
        'completion:print a shell completion script'
        'version:print the version'
        'help:print help for a command'
    )
    _describe -t commands 'niri-powerctl command' commands
}

_niri_powerctl_policy() {
    _arguments -C '1:policy command:->command' '*:: :->args'
    case $state in
        command) _values 'policy command' apply show ;;
        args)
            case $words[1] in
                apply)
                    _arguments '--source=[power source]:source:(ac battery auto)' \
                               '--dry-run[print the actions without applying]'
                    ;;
                show) _arguments '--json[print JSON]' ;;
            esac
            ;;
    esac
}

_niri_powerctl_display() {
    _arguments -C '1:display command:->command' '*:: :->args'
    case $state in
        command) _values 'display command' get set ;;
        args)
            case $words[1] in
                get) _arguments '--json[print JSON]' ;;
                set)
                    _arguments '--refresh=[refresh rate in Hz]:hz:_message "refresh rate in Hz"' \
                               '--vrr=[variable refresh rate]:state:(on off)' \
                               '--dry-run[print the actions without applying]'
                    ;;
            esac
            ;;
    esac
}

_niri_powerctl_session() {
    _arguments -C '1:session command:->command' '*:: :->args'
    case $state in
        command) _values 'session command' get set ;;
        args)
            case $words[1] in
                get) _arguments '--json[print JSON]' ;;
                set) _values 'session mode' eco normal auto ;;
            esac
            ;;
    esac
}

_niri_powerctl_gpu() {
    _arguments -C '1:gpu command:->command' '*:: :->args'
    case $state in
        command) _values 'gpu command' status on off pin run ;;
        args)
            case $words[1] in
                status) _arguments '--json[print JSON]' ;;
                on|off) _arguments '--dry-run[print the actions without applying]' ;;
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

_niri_powerctl_watch() {
    _arguments -C '1:watch command:->command' '*:: :->args'
    case $state in
        command)
            _values 'watch command' status reload
            _arguments '--once[apply the policy once and exit]'
            ;;
    esac
}

_niri_powerctl_config() {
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

local state
typeset -A opt_args
    _arguments -C \
        '(-h --help)'{-h,--help}'[print help]' \
        '--version[print the version]' \
        '--verbose[log informational messages]' \
        '--root=[sysfs root]:directory:_directories' \
        '*--config=[extra config layer]:file:_files' \
        '--color=[colour mode]:mode:(auto always never)' \
        '1:command:->command' \
        '*:: :->args'
    case $state in
        command) _niri_powerctl_commands ;;
        args)
            case $words[1] in
                status) _arguments '--json[print JSON]' ;;
                policy) _niri_powerctl_policy ;;
                display) _niri_powerctl_display ;;
                session) _niri_powerctl_session ;;
                gpu) _niri_powerctl_gpu ;;
                gpu-run)
                    if (( $#words == 2 )); then
                        _alternative 'commands:command:_command_names -e' 'files:file:_files'
                    else
                        _files
                    fi
                    ;;
                watch) _niri_powerctl_watch ;;
                config) _niri_powerctl_config ;;
                completion) _values 'shell' bash zsh fish ;;
                help) _niri_powerctl_commands ;;
            esac
            ;;
    esac
)ZSH"};
    if (shell == "fish")
        return std::string{R"FISH(# fish completion for niri-powerctl and its npctl symlink
set -l niri_powerctl_commands status policy display session gpu gpu-run watch config completion version help

for cmd in niri-powerctl npctl
    complete -c $cmd -f

    complete -c $cmd -s h -l help -d 'print help'
    complete -c $cmd -l version -d 'print the version'
    complete -c $cmd -l verbose -d 'log informational messages'
    complete -c $cmd -l root -r -F -d 'sysfs root'
    complete -c $cmd -l config -r -F -d 'extra config layer'
    complete -c $cmd -l color -r -a 'auto always never' -d 'colour mode'

    complete -c $cmd -n '__fish_use_subcommand' -a status -d 'power source, charge, PPD profile and dGPU'
    complete -c $cmd -n '__fish_use_subcommand' -a policy -d 'show or apply the policy for a source'
    complete -c $cmd -n '__fish_use_subcommand' -a display -d 'read or change the output mode'
    complete -c $cmd -n '__fish_use_subcommand' -a session -d 'choose the niri eco or normal session'
    complete -c $cmd -n '__fish_use_subcommand' -a gpu -d 'inspect or control the discrete GPU'
    complete -c $cmd -n '__fish_use_subcommand' -a gpu-run -d 'run one command with the discrete GPU'
    complete -c $cmd -n '__fish_use_subcommand' -a watch -d 'follow the AC adapter in the foreground'
    complete -c $cmd -n '__fish_use_subcommand' -a config -d 'inspect the configuration layers'
    complete -c $cmd -n '__fish_use_subcommand' -a completion -d 'print a shell completion script'
    complete -c $cmd -n '__fish_use_subcommand' -a version -d 'print the version'
    complete -c $cmd -n '__fish_use_subcommand' -a help -d 'print help for a command'

    complete -c $cmd -n '__fish_seen_subcommand_from status' -l json -d 'print JSON'

    complete -c $cmd -n '__fish_seen_subcommand_from policy; and not __fish_seen_subcommand_from apply show' -a 'apply show' -d 'policy command'
    complete -c $cmd -n '__fish_seen_subcommand_from policy; and __fish_seen_subcommand_from apply' -l source -r -a 'ac battery auto' -d 'power source'
    complete -c $cmd -n '__fish_seen_subcommand_from policy; and __fish_seen_subcommand_from apply' -l dry-run -d 'print the actions without applying'
    complete -c $cmd -n '__fish_seen_subcommand_from policy; and __fish_seen_subcommand_from show' -l json -d 'print JSON'

    complete -c $cmd -n '__fish_seen_subcommand_from display; and not __fish_seen_subcommand_from get set' -a 'get set' -d 'display command'
    complete -c $cmd -n '__fish_seen_subcommand_from display; and __fish_seen_subcommand_from get' -l json -d 'print JSON'
    complete -c $cmd -n '__fish_seen_subcommand_from display; and __fish_seen_subcommand_from set' -l refresh -r -d 'refresh rate in Hz'
    complete -c $cmd -n '__fish_seen_subcommand_from display; and __fish_seen_subcommand_from set' -l vrr -r -a 'on off' -d 'variable refresh rate'
    complete -c $cmd -n '__fish_seen_subcommand_from display; and __fish_seen_subcommand_from set' -l dry-run -d 'print the actions without applying'

    complete -c $cmd -n '__fish_seen_subcommand_from session; and not __fish_seen_subcommand_from get set' -a 'get set' -d 'session command'
    complete -c $cmd -n '__fish_seen_subcommand_from session; and __fish_seen_subcommand_from get' -l json -d 'print JSON'
    complete -c $cmd -n '__fish_seen_subcommand_from session; and __fish_seen_subcommand_from set' -a 'eco normal auto' -d 'session mode'

    complete -c $cmd -n '__fish_seen_subcommand_from gpu; and not __fish_seen_subcommand_from status on off pin run' -a 'status on off pin run' -d 'gpu command'
    complete -c $cmd -n '__fish_seen_subcommand_from gpu; and __fish_seen_subcommand_from status' -l json -d 'print JSON'
    complete -c $cmd -n '__fish_seen_subcommand_from gpu; and __fish_seen_subcommand_from on off' -l dry-run -d 'print the actions without applying'
    complete -c $cmd -n '__fish_seen_subcommand_from gpu; and __fish_seen_subcommand_from pin' -a 'on off' -d 'pin state'
    complete -c $cmd -n '__fish_seen_subcommand_from gpu; and __fish_seen_subcommand_from run' -a '(__fish_complete_command)'
    complete -c $cmd -n '__fish_seen_subcommand_from gpu; and __fish_seen_subcommand_from run' -F
    complete -c $cmd -n '__fish_seen_subcommand_from gpu-run' -a '(__fish_complete_command)'
    complete -c $cmd -n '__fish_seen_subcommand_from gpu-run' -F

    complete -c $cmd -n '__fish_seen_subcommand_from watch; and not __fish_seen_subcommand_from status reload' -a 'status reload' -d 'watch command'
    complete -c $cmd -n '__fish_seen_subcommand_from watch; and not __fish_seen_subcommand_from status reload' -l once -d 'apply the policy once and exit'

    complete -c $cmd -n '__fish_seen_subcommand_from config; and not __fish_seen_subcommand_from show path validate' -a 'show path validate' -d 'config command'
    complete -c $cmd -n '__fish_seen_subcommand_from config; and __fish_seen_subcommand_from show' -l json -d 'print JSON'

    complete -c $cmd -n '__fish_seen_subcommand_from completion' -a 'bash zsh fish' -d 'shell'
    complete -c $cmd -n '__fish_seen_subcommand_from help' -a "$niri_powerctl_commands" -d 'command'
end
)FISH"};
    return std::unexpected(Error::Unsupported);
}

}
