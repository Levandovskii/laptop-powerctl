#include "powerctl/config.h"
#include "powerctl/gpu.h"
#include "powerctl/log.h"
#include "powerctl/power.h"
#include "powerctl/status.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEFAULT_SYSFS_ROOT "/sys"
#define DEFAULT_CONFIG_PATH "/etc/powerctl.conf"
#define SESSION_INCLUDE_REL "/.config/niri/power-mode.kdl"
#define PATH_BUFFER_LEN 512

static volatile sig_atomic_t gStopFlag;

static void handleStop(int signalNumber) {
    (void)signalNumber;
    gStopFlag = 1;
}

static void printUsage(FILE* stream, const char* program) {
    fprintf(stream, "usage: %s [OPTIONS] <command> [arguments]\n\n", program);
    fprintf(stream, "commands:\n");
    fprintf(stream,
            "  status                     power source, charge, PPD profile, dGPU, display mode\n");
    fprintf(stream,
            "  apply [ac|battery|auto]    apply the policy for that source (default: auto)\n");
    fprintf(stream,
            "  watch                      follow AC/battery; manual profile changes are kept\n");
    fprintf(stream, "                             until the power source changes\n");
    fprintf(stream,
            "  gpu status                 modules, pin and processes holding /dev/nvidia*\n");
    fprintf(stream,
            "  gpu on|off                 load or unload the nvidia stack via powerctl-helper\n");
    fprintf(stream, "  gpu pin on|off             keep the dGPU loaded while a job runs\n");
    fprintf(stream, "  gpu run <cmd> [args...]    load, run, unload (alias: gpu-run)\n");
    fprintf(stream,
            "  session eco|normal|auto    niri session mode, eco hides the dGPU (relogin)\n\n");
    fprintf(stream, "options:\n");
    fprintf(stream, "  --root DIR       sysfs root, default /sys\n");
    fprintf(stream, "  --config PATH    config file, default /etc/powerctl.conf\n");
    fprintf(stream, "  --dry-run        print what would be done, change nothing\n");
    fprintf(stream, "  --verbose        log info messages to stderr\n");
    fprintf(stream, "  -h, --help       show this help\n\n");
    fprintf(stream, "configuration keys and caveats: man powerctl\n");
}

static void compactTrailingFlags(int* argCount, char* args[], bool* dryRun, bool* verbose) {
    int kept = 0;
    for (int i = 0; i < *argCount; i++) {
        if (strcmp(args[i], "--dry-run") == 0) {
            *dryRun = true;
            continue;
        }
        if (strcmp(args[i], "--verbose") == 0) {
            *verbose = true;
            continue;
        }
        args[kept++] = args[i];
    }
    *argCount = kept;
}

static PowerSource parseSource(const char* name, const char* sysfsRoot) {
    if (name == NULL || strcmp(name, "auto") == 0)
        return powerSourceOf(sysfsRoot);
    if (strcmp(name, "ac") == 0)
        return POWER_AC;
    if (strcmp(name, "battery") == 0)
        return POWER_BATTERY;
    return POWER_UNKNOWN;
}

static const char* gpuStateName(GpuState state) {
    if (state == GPU_LOADED)
        return "loaded";
    if (state == GPU_UNLOADED)
        return "unloaded";
    return "unknown";
}

static int commandGpuStatus(const GpuPaths* paths) {
    char busy[128];
    int busyCount = gpuBusyDescribe(paths, busy, sizeof busy);
    printf("state: %s\n", gpuStateName(gpuStateOf(paths)));
    printf("pinned: %s\n", gpuPinned(paths) ? "yes" : "no");
    if (busyCount > 0)
        printf("busy: %d pids %s\n", busyCount, busy);
    else
        printf("busy: 0\n");
    return 0;
}

static int commandGpu(const GpuPaths* paths, int argCount, char* args[], bool dryRun) {
    if (argCount < 1) {
        fprintf(stderr, "usage: gpu status|on|off|pin on|off|run <command> [args...]\n");
        return 2;
    }
    if (strcmp(args[0], "status") == 0)
        return commandGpuStatus(paths);
    if (strcmp(args[0], "off") == 0)
        return gpuUnload(paths, dryRun) == 0 ? 0 : 1;
    if (strcmp(args[0], "on") == 0)
        return gpuLoad(paths, dryRun) == 0 ? 0 : 1;
    if (strcmp(args[0], "pin") == 0) {
        if (argCount < 2) {
            fprintf(stderr, "usage: gpu pin on|off\n");
            return 2;
        }
        return gpuPinWrite(paths, strcmp(args[1], "on") == 0) == 0 ? 0 : 1;
    }
    if (strcmp(args[0], "run") == 0) {
        if (argCount < 2) {
            fprintf(stderr, "usage: gpu run <command> [args...]\n");
            return 2;
        }
        return gpuRun(paths, argCount - 1, args + 1);
    }
    fprintf(stderr, "unknown gpu command: %s\n", args[0]);
    return 2;
}

static int buildSessionPath(const char* home, char* out, size_t outSize) {
    size_t homeLen = strlen(home);
    size_t relLen = strlen(SESSION_INCLUDE_REL);
    if (homeLen + relLen + 1 > outSize)
        return -1;
    memcpy(out, home, homeLen);
    memcpy(out + homeLen, SESSION_INCLUDE_REL, relLen + 1);
    return 0;
}

static int commandSession(const char* sysfsRoot, const Config* cfg, int argCount, char* args[]) {
    if (argCount < 1) {
        fprintf(stderr, "usage: session eco|normal|auto\n");
        return 2;
    }
    bool eco = false;
    if (strcmp(args[0], "auto") == 0) {
        eco = cfg->gpuEco != 0 && powerSourceOf(sysfsRoot) == POWER_BATTERY;
    } else if (strcmp(args[0], "eco") == 0) {
        eco = true;
    } else if (strcmp(args[0], "normal") != 0) {
        fprintf(stderr, "unknown session mode: %s\n", args[0]);
        return 2;
    }
    const char* home = getenv("HOME");
    if (home == NULL) {
        logError("HOME is not set");
        return 1;
    }
    char path[PATH_BUFFER_LEN];
    if (buildSessionPath(home, path, sizeof path) != 0) {
        logError("session include path is too long");
        return 1;
    }
    if (gpuSessionModeWrite(path, eco) != 0) {
        logError("cannot write %s", path);
        return 1;
    }
    printf("session mode: %s (relogin required)\n", eco ? "eco" : "normal");
    return 0;
}

int main(int argc, char* argv[]) {
    const char* sysfsRoot = DEFAULT_SYSFS_ROOT;
    const char* configPath = DEFAULT_CONFIG_PATH;
    bool dryRun = false;
    int index = 1;

    while (index < argc) {
        const char* current = argv[index];
        if (strcmp(current, "--root") == 0 && index + 1 < argc) {
            sysfsRoot = argv[index + 1];
            index += 2;
        } else if (strcmp(current, "--config") == 0 && index + 1 < argc) {
            configPath = argv[index + 1];
            index += 2;
        } else if (strcmp(current, "--dry-run") == 0) {
            dryRun = true;
            index++;
        } else if (strcmp(current, "--verbose") == 0) {
            logSetVerbose(true);
            index++;
        } else if (strcmp(current, "--help") == 0 || strcmp(current, "-h") == 0) {
            printUsage(stdout, argv[0]);
            return 0;
        } else if (current[0] == '-' && current[1] != '\0') {
            printUsage(stderr, argv[0]);
            return 2;
        } else {
            break;
        }
    }

    if (index >= argc) {
        printUsage(stderr, argv[0]);
        return 2;
    }

    const char* command = argv[index];
    int argCount = argc - index - 1;
    char** args = argv + index + 1;

    signal(SIGPIPE, SIG_IGN);

    bool passThrough =
        (strcmp(command, "gpu") == 0 && argCount > 0 && strcmp(args[0], "run") == 0) ||
        strcmp(command, "gpu-run") == 0;
    if (!passThrough) {
        bool trailingVerbose = false;
        compactTrailingFlags(&argCount, args, &dryRun, &trailingVerbose);
        if (trailingVerbose)
            logSetVerbose(true);
    }

    Config cfg;
    configLoad(configPath, &cfg);

    if (strcmp(command, "status") == 0)
        return statusPrint(sysfsRoot, &cfg) == 0 ? 0 : 1;

    if (strcmp(command, "apply") == 0) {
        PowerSource source = parseSource(argCount > 0 ? args[0] : NULL, sysfsRoot);
        if (source == POWER_UNKNOWN) {
            logError("cannot determine power source");
            return 1;
        }
        return powerApply(&cfg, sysfsRoot, source, dryRun) == 0 ? 0 : 1;
    }

    if (strcmp(command, "watch") == 0) {
        struct sigaction action;
        memset(&action, 0, sizeof action);
        action.sa_handler = handleStop;
        sigaction(SIGINT, &action, NULL);
        sigaction(SIGTERM, &action, NULL);
        return powerWatch(&cfg, sysfsRoot, &gStopFlag) == 0 ? 0 : 1;
    }

    GpuPaths gpuPaths;
    gpuPathsDefault(&gpuPaths);
    gpuPaths.sysfsRoot = sysfsRoot;

    if (strcmp(command, "gpu") == 0)
        return commandGpu(&gpuPaths, argCount, args, dryRun);

    if (strcmp(command, "gpu-run") == 0) {
        if (argCount < 1) {
            fprintf(stderr, "usage: gpu-run <command> [args...]\n");
            return 2;
        }
        return gpuRun(&gpuPaths, argCount, args);
    }

    if (strcmp(command, "session") == 0)
        return commandSession(sysfsRoot, &cfg, argCount, args);

    logError("unknown command: %s", command);
    printUsage(stderr, argv[0]);
    return 2;
}
