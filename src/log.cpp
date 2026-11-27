#include "powerctl/log.hpp"

namespace powerctl {
namespace {

bool gVerbose{false};

}

void setVerbose(bool enabled) {
    gVerbose = enabled;
}

bool verbose() {
    return gVerbose;
}

} // namespace powerctl
