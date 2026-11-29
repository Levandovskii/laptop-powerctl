#include "niri-powerctl/log.hpp"

namespace niri_powerctl {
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
