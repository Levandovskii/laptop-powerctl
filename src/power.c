#include "powerctl/power.h"

#include "powerctl/display.h"
#include "powerctl/exec.h"
#include "powerctl/gpu.h"
#include "powerctl/log.h"
#include "powerctl/notify.h"
#include "powerctl/pm.h"
#include "powerctl/sysfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define DRIFT_RETRY_TICKS 15
#define PATH_BUFFER_LEN 512

PowerSource powerSourceOf(const char* sysfsRoot) {
    char value[8];
    if (sysfsReadString(sysfsRoot, "class/power_supply/ADP0/online", value, sizeof value) != 0)
        return POWER_UNKNOWN;
    return strcmp(value, "1") == 0 ? POWER_AC : POWER_BATTERY;
}

const char* powerProfileFor(const Config* cfg, PowerSource src) {
    return src == POWER_BATTERY ? cfg->batteryProfile : cfg->acProfile;
}

int powerCurrentProfile(char* buf, size_t bufSize) {
    return commandCaptureLine("powerprofilesctl get 2>/dev/null", buf, bufSize);
}

int powerApplyProfile(const Config* cfg, PowerSource src, bool dryRun) {
    const char* profile = powerProfileFor(cfg, src);
    if (dryRun) {
        printf("would set profile=%s\n", profile);
        return 0;
    }
    char* argv[] = {"powerprofilesctl", "set", (char*)profile, NULL};
    if (commandRun(argv, EXEC_TIMEOUT_MS) != 0) {
        logWarn("failed to set power profile: %s", profile);
        return -1;
    }
    logInfo("power profile set to %s", profile);
    return 0;
}

bool powerShouldUnloadGpu(const Config* cfg, PowerSource src, bool sessionIsEco) {
    return src == POWER_BATTERY && cfg->gpuEco != 0 && sessionIsEco;
}

static const char* sessionIncludePath(void) {
    static char path[PATH_BUFFER_LEN];
    const char* home = getenv("HOME");
    if (home == NULL || home[0] == '\0')
        return NULL;
    size_t homeLen = strlen(home);
    const char* relative = "/.config/niri/power-mode.kdl";
    size_t relativeLen = strlen(relative);
    if (homeLen + relativeLen + 1 > sizeof path)
        return NULL;
    memcpy(path, home, homeLen);
    memcpy(path + homeLen, relative, relativeLen + 1);
    return path;
}

int powerApply(const Config* cfg, const char* sysfsRoot, PowerSource src, bool dryRun) {
    int profileResult = powerApplyProfile(cfg, src, dryRun);
    displayApply(cfg, src, dryRun);
    pmApply(cfg, sysfsRoot, src, dryRun);
    const char* sessionPath = sessionIncludePath();
    bool sessionIsEco = sessionPath != NULL && gpuSessionModeIsEco(sessionPath);
    if (powerShouldUnloadGpu(cfg, src, sessionIsEco)) {
        GpuPaths gpuPaths;
        gpuPathsDefault(&gpuPaths);
        gpuPaths.sysfsRoot = sysfsRoot;
        gpuUnload(&gpuPaths, dryRun);
    }
    if (dryRun || cfg->notify == 0)
        return profileResult == 0 ? 0 : -1;
    const char* summary = src == POWER_BATTERY ? "Power: battery" : "Power: AC";
    const char* profile = powerProfileFor(cfg, src);
    const char* mode = src == POWER_BATTERY ? cfg->batteryMode : cfg->acMode;
    char body[128];
    int written = snprintf(body, sizeof body, "profile=%s mode=%s", profile, mode);
    if (written < 0 || (size_t)written >= sizeof body)
        snprintf(body, sizeof body, "profile=%s", profile);
    notifySend(summary, body);
    return profileResult == 0 ? 0 : -1;
}

static void copyText(char* dst, size_t dstSize, const char* value) {
    if (dstSize == 0)
        return;
    size_t len = strlen(value);
    if (len >= dstSize)
        len = dstSize - 1;
    memcpy(dst, value, len);
    dst[len] = '\0';
}

int powerWatchRun(const Config* cfg, const PowerWatchIo* io, int maxTicks) {
    PowerSource previous = POWER_UNKNOWN;
    char current[CONFIG_PROFILE_LEN];
    char overrideValue[CONFIG_PROFILE_LEN] = "";
    int failures = 0;
    bool started = false;
    for (int tick = 0; maxTicks < 0 || tick < maxTicks; tick++) {
        if (io->stopFlag != NULL && *io->stopFlag != 0)
            break;
        PowerSource source = io->readSource(io->ctx);
        if (source == POWER_UNKNOWN) {
            io->sleepMs(io->ctx, cfg->pollIntervalMs);
            continue;
        }
        const char* desired = powerProfileFor(cfg, source);
        bool transition = !started || source != previous;
        bool attempt = false;
        if (transition) {
            overrideValue[0] = '\0';
            attempt = true;
        } else if (io->readProfile != NULL &&
                   io->readProfile(io->ctx, current, sizeof current) == 0) {
            if (strcmp(current, desired) == 0) {
                attempt = false;
            } else if (overrideValue[0] != '\0' && strcmp(current, overrideValue) == 0) {
                attempt = false;
            } else if (failures == 0) {
                copyText(overrideValue, sizeof overrideValue, current);
                logInfo("keeping manually selected profile %s until the power source changes",
                        current);
                attempt = false;
            } else if ((tick % DRIFT_RETRY_TICKS) == 0) {
                attempt = true;
            }
        }
        if (attempt) {
            if (io->apply(io->ctx, cfg, source) == 0)
                failures = 0;
            else
                failures++;
        }
        previous = source;
        started = true;
        io->sleepMs(io->ctx, cfg->pollIntervalMs);
    }
    return 0;
}

static PowerSource realReadSource(void* ctx) {
    return powerSourceOf((const char*)ctx);
}

static int realReadProfile(void* ctx, char* buf, size_t bufSize) {
    (void)ctx;
    return powerCurrentProfile(buf, bufSize);
}

static int realApply(void* ctx, const Config* cfg, PowerSource source) {
    (void)ctx;
    return powerApply(cfg, (const char*)ctx, source, false);
}

static void realSleep(void* ctx, int ms) {
    (void)ctx;
    struct timespec duration;
    duration.tv_sec = ms / 1000;
    duration.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&duration, NULL);
}

int powerWatch(const Config* cfg, const char* sysfsRoot, volatile sig_atomic_t* stopFlag) {
    PowerWatchIo io = {
        .readSource = realReadSource,
        .readProfile = realReadProfile,
        .apply = realApply,
        .sleepMs = realSleep,
        .stopFlag = stopFlag,
        .ctx = (void*)sysfsRoot,
    };
    return powerWatchRun(cfg, &io, -1);
}
