#include "laptop-powerctl/log.hpp"

#include <string>

namespace laptop_powerctl {
namespace {

bool gVerbose{false};
bool gQuiet{false};
bool gPlanToStderr{false};
std::string gProgramName{"laptop-powerctl"};

}

void setVerbose(bool enabled) {
    gVerbose = enabled;
}

bool verbose() {
    return gVerbose;
}

void setQuiet(bool enabled) {
    gQuiet = enabled;
}

bool quiet() {
    return gQuiet;
}

void setPlanToStderr(bool enabled) {
    gPlanToStderr = enabled;
}

bool planToStderr() {
    return gPlanToStderr;
}

void setProgramName(std::string_view name) {
    gProgramName = std::string{name};
}

std::string_view programName() {
    return gProgramName;
}

}
