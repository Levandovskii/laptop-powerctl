#include "niri-powerctl/cli.hpp"

#include "niri-powerctl/color.hpp"
#include "niri-powerctl/completion.hpp"

#include <format>
#include <print>

namespace niri_powerctl::cli {

int exitCodeFor(niri_powerctl::Error error) {
    switch (error) {
    case niri_powerctl::Error::Usage:
        return 2;
    case niri_powerctl::Error::Busy:
        return 3;
    default:
        return 1;
    }
}

int reportError(niri_powerctl::Error error, std::string_view message) {
    std::println(stderr,
                 "{}",
                 niri_powerctl::paintErr(std::format("niri-powerctl: error: {}", message),
                                         niri_powerctl::COLOR_RED));
    return exitCodeFor(error);
}

int commandCompletion(std::span<const std::string_view> arguments, std::string_view program) {
    if (arguments.size() != 1) {
        std::println(stderr, "usage: {} completion <bash|zsh|fish>", program);
        return 2;
    }
    const auto script = niri_powerctl::completion(arguments.front());
    if (!script) {
        std::println(stderr, "niri-powerctl: error: unsupported shell \"{}\"", arguments.front());
        return 2;
    }
    std::print("{}", *script);
    return 0;
}

}
