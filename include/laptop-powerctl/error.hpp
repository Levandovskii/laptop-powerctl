#pragma once

#include <cstdint>
#include <string_view>

namespace laptop_powerctl {

enum class Error : std::uint8_t {
    NotFound,
    Io,
    Usage,
    Busy,
    Unsupported,
    Spawn,
    Timeout,
    Invalid,
    Ambiguous,
};

std::string_view describe(Error error);

}
