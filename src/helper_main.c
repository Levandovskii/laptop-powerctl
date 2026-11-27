#include "powerctl/helper.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void printUsage(const char* program) {
    fprintf(
        stderr, "usage: %s gpu-off|gpu-on|pm-set <key> <value>|usb-autosuspend auto|on\n", program);
}

int main(int argc, char* argv[]) {
    if (!helperCallerAllowed()) {
        fprintf(stderr, "powerctl-helper: caller is not in group wheel\n");
        return 1;
    }
    unsetenv("LD_PRELOAD");
    unsetenv("LD_LIBRARY_PATH");
    unsetenv("LD_AUDIT");
    unsetenv("MODPROBE_OPTIONS");
    setenv("PATH", "/usr/sbin:/sbin:/usr/bin:/bin", 1);
    GpuPaths paths;
    gpuPathsDefault(&paths);
    if (argc >= 2 && strcmp(argv[1], "gpu-off") == 0 && argc == 2)
        return helperGpuOff(&paths);
    if (argc >= 2 && strcmp(argv[1], "gpu-on") == 0 && argc == 2)
        return helperGpuOn(&paths);
    if (argc == 4 && strcmp(argv[1], "pm-set") == 0)
        return helperPmSet(paths.sysfsRoot, argv[2], argv[3]);
    if (argc == 3 && strcmp(argv[1], "usb-autosuspend") == 0)
        return helperUsbAutosuspend(paths.sysfsRoot, argv[2]);
    printUsage(argv[0]);
    return 2;
}
