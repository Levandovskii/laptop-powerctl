#include "npowerctl/cli.hpp"

#include "npowerctl/color.hpp"
#include "npowerctl/completion.hpp"

#include <format>
#include <print>

namespace npowerctl::cli {

int exitCodeFor(npowerctl::Error error) {
    switch (error) {
    case npowerctl::Error::Usage:
        return 2;
    case npowerctl::Error::Busy:
        return 3;
    default:
        return 1;
    }
}

int reportError(npowerctl::Error error, std::string_view message) {
    std::println(
        stderr,
        "{}",
        npowerctl::paintErr(std::format("npowerctl: error: {}", message), npowerctl::COLOR_RED));
    return exitCodeFor(error);
}

int commandCompletion(std::span<const std::string_view> arguments, std::string_view program) {
    if (arguments.size() != 1) {
        std::println(stderr, "usage: {} completion <bash|zsh>", program);
        return 2;
    }
    const auto script = npowerctl::completion(arguments.front());
    if (!script) {
        std::println(stderr, "npowerctl: error: unsupported shell \"{}\"", arguments.front());
        return 2;
    }
    std::print("{}", *script);
    return 0;
}

} // namespace npowerctl::cli
