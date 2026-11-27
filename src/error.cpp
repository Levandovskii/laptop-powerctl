#include "powerctl/error.hpp"

namespace powerctl {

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
        case Error::Invalid:
            return "invalid value";
    }
    return "unknown error";
}

}
