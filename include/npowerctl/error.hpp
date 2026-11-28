#pragma once

#include <cstdint>
#include <string_view>

namespace npowerctl {

enum class Error : std::uint8_t {
    NotFound,
    Io,
    Usage,
    Busy,
    Unsupported,
    Spawn,
    Invalid,
};

std::string_view describe(Error error);

} // namespace npowerctl
