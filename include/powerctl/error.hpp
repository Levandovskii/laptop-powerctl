#pragma once

#include <string_view>

namespace powerctl {

enum class Error {
    NotFound,
    Io,
    Usage,
    Busy,
    Unsupported,
    Spawn,
    Invalid,
};

std::string_view describe(Error error);

} // namespace powerctl
