#include "laptop-powerctl/log.hpp"

namespace laptop_powerctl {
namespace {

bool gVerbose{false};

}

void setVerbose(bool enabled) {
    gVerbose = enabled;
}

bool verbose() {
    return gVerbose;
}

}
