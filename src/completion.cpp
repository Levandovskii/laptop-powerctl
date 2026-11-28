#include "npowerctl/completion.hpp"

#include <string>
#include <vector>

namespace npowerctl {
namespace {

const std::vector<std::string_view>& commands() {
    static const std::vector<std::string_view> list{
        "status",
        "policy",
        "display",
        "session",
        "gpu",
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
        "apply",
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

} // namespace

std::expected<std::string, Error> completion(std::string_view shell) {
    if (shell == "bash") {
        return "# bash completion for npowerctl\n"
               "complete -W \"" +
               join(commands(), " ") + " " + join(subcommands(), " ") + "\" npowerctl\n";
    }
    if (shell == "zsh") {
        std::string script = "#compdef npowerctl\n"
                             "_npowerctl() {\n"
                             "    local -a commands\n"
                             "    commands=(\n";
        for (const auto command : commands())
            script += "        '" + std::string{command} + "'\n";
        for (const auto command : subcommands())
            script += "        '" + std::string{command} + "'\n";
        script += "    )\n"
                  "    _describe 'command' commands\n"
                  "}\n"
                  "_npowerctl \"$@\"\n";
        return script;
    }
    return std::unexpected(Error::Unsupported);
}

} // namespace npowerctl
