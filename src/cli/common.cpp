#include "powerctl/cli.hpp"

#include "powerctl/color.hpp"
#include "powerctl/completion.hpp"

#include <format>
#include <print>

namespace powerctl::cli {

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


}
