#include "powerctl/gpu.h"

#include "powerctl/exec.h"
#include "powerctl/log.h"
#include "powerctl/sysfs.h"

#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

#define NVIDIA_FD_PREFIX "/dev/nvidia"
#define PIN_SUFFIX "/powerctl-gpu.pin"
#define SESSION_CARD "/dev/dri/card1"
#define SESSION_RENDER "/dev/dri/renderD129"
#define HELPER_DEFAULT_PATH "/usr/local/bin/powerctl-helper"
#define PATH_LEN 512

static int pathJoin(char* out, size_t outSize, const char* left, const char* right) {
    size_t leftLen = strlen(left);
    size_t rightLen = strlen(right);
    if (leftLen + 1 + rightLen + 1 > outSize)
        return -1;
    memcpy(out, left, leftLen);
    out[leftLen] = '/';
    memcpy(out + leftLen + 1, right, rightLen);
    out[leftLen + 1 + rightLen] = '\0';
    return 0;
}

void gpuPathsDefault(GpuPaths* out) {
    static char pinPath[PATH_LEN];
    const char* runtimeDir = getenv("XDG_RUNTIME_DIR");
    if (runtimeDir == NULL || runtimeDir[0] == '\0')
        runtimeDir = "/tmp";
    if (pathJoin(pinPath, sizeof pinPath, runtimeDir, "powerctl-gpu.pin") != 0)
        pinPath[0] = '\0';
    out->sysfsRoot = "/sys";
    out->procRoot = "/proc";
    out->pinPath = pinPath;
    out->helperPath = HELPER_DEFAULT_PATH;
}

GpuState gpuStateOf(const GpuPaths* paths) {
    if (sysfsExists(paths->sysfsRoot, "module/nvidia_drm"))
        return GPU_LOADED;
    if (sysfsExists(paths->sysfsRoot, "module"))
        return GPU_UNLOADED;
    return GPU_UNKNOWN;
}

static bool pidHasNvidiaFd(const char* procRoot, const char* pid) {
    char fdDir[PATH_LEN];
    if (pathJoin(fdDir, sizeof fdDir, procRoot, pid) != 0)
        return false;
    char fdPath[PATH_LEN];
    if (pathJoin(fdPath, sizeof fdPath, fdDir, "fd") != 0)
        return false;
    DIR* dir = opendir(fdPath);
    if (dir == NULL)
        return false;
    bool found = false;
    struct dirent* entry;
    while (!found && (entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.')
            continue;
        char linkPath[PATH_LEN];
        if (pathJoin(linkPath, sizeof linkPath, fdPath, entry->d_name) != 0)
            continue;
        char target[PATH_LEN];
        ssize_t length = readlink(linkPath, target, sizeof target - 1);
        if (length <= 0)
            continue;
        target[length] = '\0';
        if (strncmp(target, NVIDIA_FD_PREFIX, strlen(NVIDIA_FD_PREFIX)) == 0)
            found = true;
    }
    closedir(dir);
    return found;
}

static bool isNumericName(const char* name) {
    if (*name == '\0')
        return false;
    for (const char* cursor = name; *cursor != '\0'; cursor++) {
        if (*cursor < '0' || *cursor > '9')
            return false;
    }
    return true;
}

int gpuBusyDescribe(const GpuPaths* paths, char* buf, size_t bufSize) {
    if (bufSize > 0)
        buf[0] = '\0';
    DIR* dir = opendir(paths->procRoot);
    if (dir == NULL)
        return 0;
    int busy = 0;
    size_t used = 0;
    struct dirent* entry;
    while ((entry = readdir(dir)) != NULL) {
        if (!isNumericName(entry->d_name))
            continue;
        if (!pidHasNvidiaFd(paths->procRoot, entry->d_name))
            continue;
        busy++;
        if (used + strlen(entry->d_name) + 2 < bufSize) {
            if (used > 0) {
                buf[used] = ' ';
                used++;
            }
            size_t nameLen = strlen(entry->d_name);
            memcpy(buf + used, entry->d_name, nameLen);
            used += nameLen;
            buf[used] = '\0';
        }
    }
    closedir(dir);
    return busy;
}

int gpuBusyCount(const GpuPaths* paths) {
    return gpuBusyDescribe(paths, NULL, 0);
}

int gpuPinWrite(const GpuPaths* paths, bool pinned) {
    if (!pinned) {
        if (unlink(paths->pinPath) == 0 || errno == ENOENT)
            return 0;
        return -1;
    }
    FILE* file = fopen(paths->pinPath, "w");
    if (file == NULL)
        return -1;
    int written = fprintf(file, "%d\n", (int)getpid());
    int closeResult = fclose(file);
    if (written <= 0 || closeResult != 0) {
        unlink(paths->pinPath);
        return -1;
    }
    return 0;
}

bool gpuPinned(const GpuPaths* paths) {
    FILE* file = fopen(paths->pinPath, "r");
    if (file == NULL)
        return false;
    int pid = 0;
    int matched = fscanf(file, "%d", &pid);
    fclose(file);
    if (matched != 1 || pid <= 0) {
        unlink(paths->pinPath);
        return false;
    }
    if (kill((pid_t)pid, 0) == 0 || errno == EPERM)
        return true;
    unlink(paths->pinPath);
    return false;
}

int gpuBuildHelperArgv(const char* helperPath,
                       const char* operation,
                       char** argv,
                       size_t argvSize) {
    if (argvSize < 3)
        return -1;
    argv[0] = (char*)helperPath;
    argv[1] = (char*)operation;
    argv[2] = NULL;
    return 0;
}

static int
gpuCallHelper(const GpuPaths* paths, const char* operation, bool dryRun, const char* description) {
    char* argv[3] = {0};
    if (gpuBuildHelperArgv(paths->helperPath, operation, argv, 3) != 0)
        return -1;
    if (dryRun) {
        printf("would run: %s %s\n", argv[0], argv[1]);
        return 0;
    }
    if (commandRunInherit(argv, EXEC_TIMEOUT_MS * 6) != 0) {
        logWarn("failed to %s", description);
        return -1;
    }
    return 0;
}

int gpuUnload(const GpuPaths* paths, bool dryRun) {
    if (gpuPinned(paths)) {
        logWarn("dGPU is pinned by a running gpu-run session");
        return -1;
    }
    if (gpuStateOf(paths) == GPU_UNLOADED) {
        logInfo("dGPU is already unloaded");
        return 0;
    }
    char busy[128];
    if (gpuBusyDescribe(paths, busy, sizeof busy) > 0) {
        logWarn("dGPU is busy, pids: %s", busy);
        return -1;
    }
    return gpuCallHelper(paths, "gpu-off", dryRun, "unload the dGPU");
}

int gpuLoad(const GpuPaths* paths, bool dryRun) {
    if (gpuStateOf(paths) == GPU_LOADED) {
        logInfo("dGPU is already loaded");
        return 0;
    }
    return gpuCallHelper(paths, "gpu-on", dryRun, "load the dGPU");
}

int gpuSessionModeContent(bool eco, char* buf, size_t bufSize) {
    const char* text = "";
    if (eco)
        text = "debug {\n"
               "    ignore-drm-device \"" SESSION_CARD "\"\n"
               "    ignore-drm-device \"" SESSION_RENDER "\"\n"
               "}\n";
    size_t length = strlen(text);
    if (length + 1 > bufSize)
        return -1;
    memcpy(buf, text, length + 1);
    return 0;
}

int gpuSessionModeWrite(const char* path, bool eco) {
    char content[256];
    if (gpuSessionModeContent(eco, content, sizeof content) != 0)
        return -1;
    FILE* file = fopen(path, "w");
    if (file == NULL)
        return -1;
    size_t length = strlen(content);
    size_t written = fwrite(content, 1, length, file);
    int closeResult = fclose(file);
    if (written != length || closeResult != 0)
        return -1;
    return 0;
}

bool gpuSessionModeIsEco(const char* path) {
    FILE* file = fopen(path, "r");
    if (file == NULL)
        return false;
    char line[256];
    bool eco = false;
    while (fgets(line, sizeof line, file) != NULL) {
        if (strstr(line, "ignore-drm-device") != NULL) {
            eco = true;
            break;
        }
    }
    fclose(file);
    return eco;
}

static int gpuRunCommand(char* argv[]) {
    pid_t pid = 0;
    if (posix_spawnp(&pid, argv[0], NULL, NULL, argv, environ) != 0)
        return -1;
    int status = 0;
    while (waitpid(pid, &status, 0) == -1 && errno == EINTR) {
    }
    if (!WIFEXITED(status))
        return 1;
    return WEXITSTATUS(status);
}

int gpuRun(const GpuPaths* paths, int argc, char* argv[]) {
    if (argc < 1 || argv[0] == NULL) {
        logError("gpu-run needs a command");
        return 2;
    }
    if (gpuPinned(paths)) {
        logError("another gpu-run session is already active");
        return 1;
    }
    if (gpuPinWrite(paths, true) != 0) {
        logError("cannot create pin file: %s", paths->pinPath);
        return 1;
    }
    int result = 1;
    if (gpuLoad(paths, false) != 0) {
        logError("cannot load nvidia modules");
        gpuPinWrite(paths, false);
        return 1;
    }
    int commandStatus = gpuRunCommand(argv);
    if (commandStatus < 0) {
        logError("cannot run %s", argv[0]);
        result = 1;
    } else {
        result = commandStatus;
    }
    gpuPinWrite(paths, false);
    if (gpuUnload(paths, false) != 0)
        logWarn("dGPU left loaded, run `powerctl gpu off` later");
    return result;
}
