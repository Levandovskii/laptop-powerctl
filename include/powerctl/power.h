#ifndef POWERCTL_POWER_H
#define POWERCTL_POWER_H

#include "powerctl/config.h"

#include <signal.h>
#include <stdbool.h>

typedef enum { POWER_AC, POWER_BATTERY, POWER_UNKNOWN } PowerSource;

typedef struct {
    PowerSource (*readSource)(void* ctx);
    int (*readProfile)(void* ctx, char* buf, size_t bufSize);
    int (*apply)(void* ctx, const Config* cfg, PowerSource source);
    void (*sleepMs)(void* ctx, int ms);
    volatile sig_atomic_t* stopFlag;
    void* ctx;
} PowerWatchIo;

PowerSource powerSourceOf(const char* sysfsRoot);
const char* powerProfileFor(const Config* cfg, PowerSource src);
int powerCurrentProfile(char* buf, size_t bufSize);
int powerApplyProfile(const Config* cfg, PowerSource src, bool dryRun);
bool powerShouldUnloadGpu(const Config* cfg, PowerSource src, bool sessionIsEco);
int powerApply(const Config* cfg, const char* sysfsRoot, PowerSource src, bool dryRun);
int powerWatchRun(const Config* cfg, const PowerWatchIo* io, int maxTicks);
int powerWatch(const Config* cfg, const char* sysfsRoot, volatile sig_atomic_t* stopFlag);

#endif
