#include "npowerctl/log.hpp"

namespace npowerctl {
namespace {

bool gVerbose{false};

}

void setVerbose(bool enabled) {
    gVerbose = enabled;
}

bool verbose() {
    return gVerbose;
}

} // namespace npowerctl
