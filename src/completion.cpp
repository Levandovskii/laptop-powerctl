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
    if (shell == "zsh") {
        std::string script = "#compdef niri-powerctl npctl\n"
                             "_niri-powerctl() {\n"
                             "    local -a commands\n"
                             "    commands=(\n";
        for (const auto command : commands())
            script += "        '" + std::string{command} + "'\n";
        for (const auto command : subcommands())
            script += "        '" + std::string{command} + "'\n";
        script += "    )\n"
                  "    _describe 'command' commands\n"
                  "}\n"
                  "_niri-powerctl \"$@\"\n";
        return script;
    }
    return std::unexpected(Error::Unsupported);
}

}
