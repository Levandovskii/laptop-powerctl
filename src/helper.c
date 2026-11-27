#include "powerctl/helper.h"

#include "powerctl/exec.h"
#include "powerctl/gpu.h"
#include "powerctl/pm.h"
#include "powerctl/sysfs.h"

#include <dirent.h>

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

int helperPmSet(const char* sysfsRoot, const char* key, const char* value) {
    if (!pmValueAllowed(key, value))
        return 2;
    const char* path = pmSysfsPath(key);
    if (path == NULL)
        return 2;
    if (sysfsWriteString(sysfsRoot, path, value) != 0) {
        fprintf(stderr, "cannot write %s\n", path);
        return 1;
    }
    return 0;
}

int helperUsbAutosuspend(const char* sysfsRoot, const char* value) {
    if (strcmp(value, "auto") != 0 && strcmp(value, "on") != 0)
        return 2;
    char devices[512];
    if (strlen(sysfsRoot) + strlen("/bus/usb/devices") + 1 > sizeof devices)
        return 1;
    snprintf(devices, sizeof devices, "%s/bus/usb/devices", sysfsRoot);
    DIR* dir = opendir(devices);
    if (dir == NULL)
        return 0;
    int failures = 0;
    struct dirent* entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.')
            continue;
        char relative[256];
        if (snprintf(
                relative, sizeof relative, "bus/usb/devices/%s/power/control", entry->d_name) >=
            (int)sizeof relative)
            continue;
        if (sysfsWriteString(sysfsRoot, relative, value) != 0)
            failures++;
    }
    closedir(dir);
    return failures == 0 ? 0 : 1;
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
