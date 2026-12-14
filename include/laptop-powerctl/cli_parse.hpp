#pragma once

#include <optional>
#include <string_view>
#include <vector>

#include "laptop-powerctl/cli.hpp"
#include "laptop-powerctl/color.hpp"

namespace laptop_powerctl::cli {

struct Invocation {
    Globals globals;
    std::optional<ColorMode> color;
    std::string_view command;
    std::vector<std::string_view> arguments;
    bool passThrough{false};
};

struct ParseResult {
    int earlyCode{-1};
};

ParseResult parseInvocation(int argc, char** argv, Invocation& invocation);
int dispatch(const Invocation& invocation, std::string_view program);

}
