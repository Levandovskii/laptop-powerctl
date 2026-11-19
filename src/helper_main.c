#include "powerctl/helper.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void printUsage(const char* program) {
    fprintf(stderr, "usage: %s gpu-off|gpu-on\n", program);
}

int main(int argc, char* argv[]) {
    if (!helperCallerAllowed()) {
        fprintf(stderr, "powerctl-helper: caller is not in group wheel\n");
        return 1;
    }
    unsetenv("LD_PRELOAD");
    unsetenv("LD_LIBRARY_PATH");
    unsetenv("LD_AUDIT");
    setenv("PATH", "/usr/sbin:/sbin:/usr/bin:/bin", 1);
    GpuPaths paths;
    gpuPathsDefault(&paths);
    if (argc != 2) {
        printUsage(argv[0]);
        return 2;
    }
    if (strcmp(argv[1], "gpu-off") == 0)
        return helperGpuOff(&paths);
    if (strcmp(argv[1], "gpu-on") == 0)
        return helperGpuOn(&paths);
    printUsage(argv[0]);
    return 2;
}
