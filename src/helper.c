#include "powerctl/helper.h"

#include "powerctl/exec.h"
#include "powerctl/gpu.h"

#include <grp.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define MODPROBE_PATH "/sbin/modprobe"
#define MODPROBE_TIMEOUT_MS 30000

static int modprobeRun(char* const argv[]) {
    return commandRun(argv, MODPROBE_TIMEOUT_MS);
}

static int modprobeRemove(const char* name) {
    char* argv[] = {MODPROBE_PATH, "-r", (char*)name, NULL};
    return modprobeRun(argv);
}

static int modprobeAdd(const char* name) {
    char* argv[] = {MODPROBE_PATH, (char*)name, NULL};
    return modprobeRun(argv);
}

bool helperCallerAllowed(void) {
    if (getuid() == 0)
        return true;
    struct group* wheel = getgrnam("wheel");
    if (wheel == NULL)
        return false;
    gid_t groups[NGROUPS_MAX];
    int count = getgroups((int)(sizeof groups / sizeof groups[0]), groups);
    for (int i = 0; i < count; i++) {
        if (groups[i] == wheel->gr_gid)
            return true;
    }
    return getgid() == wheel->gr_gid;
}

int helperGpuOff(const GpuPaths* paths) {
    if (gpuStateOf(paths) == GPU_UNLOADED)
        return 0;
    char busy[128];
    if (gpuBusyDescribe(paths, busy, sizeof busy) > 0) {
        fprintf(stderr, "dGPU busy, pids: %s\n", busy);
        return 2;
    }
    static const char* const order[] = {"nvidia_drm", "nvidia_uvm", "nvidia_modeset", "nvidia"};
    for (size_t i = 0; i < sizeof order / sizeof order[0]; i++) {
        if (modprobeRemove(order[i]) != 0) {
            fprintf(stderr, "cannot unload %s\n", order[i]);
            return 1;
        }
    }
    return 0;
}

int helperGpuOn(const GpuPaths* paths) {
    if (gpuStateOf(paths) == GPU_LOADED)
        return 0;
    if (modprobeAdd("nvidia_drm") != 0) {
        fprintf(stderr, "cannot load nvidia_drm\n");
        return 1;
    }
    if (modprobeAdd("nvidia_uvm") != 0) {
        fprintf(stderr, "cannot load nvidia_uvm\n");
        return 1;
    }
    return 0;
}
