#include "powerctl/pm.hpp"

#include <cstdlib>
#include <cstring>
#include <print>
#include <string>

namespace {

int exitCodeFor(powerctl::Error error) {
    if (error == powerctl::Error::Busy)
        return 3;
    if (error == powerctl::Error::Invalid)
        return 2;
    return 1;
}

void printUsage(std::string_view program) {
    std::println(stderr,
                 "usage: {} gpu-off|gpu-on|pm-set <key> <value>|profile-set <name>|"
                 "usb-autosuspend <auto|on>",
                 program);
}

}

int main(int argc, char** argv) {
    if (!powerctl::callerAllowed()) {
        std::println(stderr, "powerctl-helper: caller is not in group wheel");
        return 1;
    }
    unsetenv("LD_PRELOAD");
    unsetenv("LD_LIBRARY_PATH");
    unsetenv("LD_AUDIT");
    unsetenv("MODPROBE_OPTIONS");
    setenv("PATH", "/usr/sbin:/sbin:/usr/bin:/bin", 1);

    const powerctl::GpuPaths paths = powerctl::gpuPathsDefault();

    if (argc == 2 && std::strcmp(argv[1], "gpu-off") == 0) {
        const auto result = powerctl::helperGpuOff(paths);
        return result ? 0 : exitCodeFor(result.error());
    }
    if (argc == 2 && std::strcmp(argv[1], "gpu-on") == 0) {
        const auto result = powerctl::helperGpuOn(paths);
        return result ? 0 : exitCodeFor(result.error());
    }
    if (argc == 4 && std::strcmp(argv[1], "pm-set") == 0) {
        const auto result = powerctl::helperPmSet(paths.sysfsRoot, argv[2], argv[3]);
        return result ? 0 : exitCodeFor(result.error());
    }
    if (argc == 3 && std::strcmp(argv[1], "profile-set") == 0) {
        const auto result = powerctl::helperProfileSet(argv[2]);
        return result ? 0 : exitCodeFor(result.error());
    }
    if (argc == 3 && std::strcmp(argv[1], "usb-autosuspend") == 0) {
        const auto result = powerctl::helperUsbAutosuspend(paths.sysfsRoot,
                                                           std::strcmp(argv[2], "auto") == 0);
        return result ? 0 : exitCodeFor(result.error());
    }
    printUsage(argv[0]);
    return 2;
}
