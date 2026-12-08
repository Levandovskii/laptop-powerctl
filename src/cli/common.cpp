#include "laptop-powerctl/cli.hpp"

#include "laptop-powerctl/color.hpp"
#include "laptop-powerctl/completion.hpp"

#include <format>
#include <print>

namespace laptop_powerctl::cli {

int exitCodeFor(laptop_powerctl::Error error) {
    switch (error) {
    case laptop_powerctl::Error::Usage:
        return 2;
    case laptop_powerctl::Error::Busy:
        return 3;
    default:
        return 1;
    }
}

int reportError(laptop_powerctl::Error error, std::string_view message) {
    std::println(stderr,
                 "{}",
                 laptop_powerctl::paintErr(std::format("laptop-powerctl: error: {}", message),
                                           laptop_powerctl::COLOR_RED));
    return exitCodeFor(error);
}

int commandCompletion(std::span<const std::string_view> arguments, std::string_view program) {
    if (arguments.size() != 1) {
        std::println(stderr, "usage: {} completion <bash|zsh|fish>", program);
        return 2;
    }
    const auto script = laptop_powerctl::completion(arguments.front());
    if (!script) {
        std::println(stderr, "laptop-powerctl: error: unsupported shell \"{}\"", arguments.front());
        return 2;
    }
    std::print("{}", *script);
    return 0;
}

}
