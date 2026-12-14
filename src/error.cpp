#include "laptop-powerctl/error.hpp"

namespace laptop_powerctl {

std::string_view describe(Error error) {
    switch (error) {
    case Error::NotFound:
        return "not found";
    case Error::Io:
        return "i/o error";
    case Error::Usage:
        return "usage error";
    case Error::Busy:
        return "resource is busy";
    case Error::Unsupported:
        return "not supported on this system";
    case Error::Spawn:
        return "cannot start a process";
    case Error::Timeout:
        return "timed out";
    case Error::Invalid:
        return "invalid value";
    case Error::Ambiguous:
        return "more than one discrete GPU found";
    }
    return "unknown error";
}

}
