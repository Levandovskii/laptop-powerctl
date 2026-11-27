#ifndef POWERCTL_PM_H
#define POWERCTL_PM_H

#include "powerctl/config.h"
#include "powerctl/power.h"

#include <stdbool.h>
#include <stddef.h>

#define PM_HELPER_ENV "POWERCTL_HELPER"
#define PM_HELPER_DEFAULT "/usr/local/bin/powerctl-helper"

typedef struct {
    const char* key;
    const char* sysfsPath;
} PmKnob;

const PmKnob* pmKnobs(size_t* count);
const char* pmSysfsPath(const char* key);
bool pmValueAllowed(const char* key, const char* value);
const char* pmValueFor(const char* key, const Config* cfg, PowerSource src);
bool pmKnobAvailable(const char* sysfsRoot, const char* key);
int pmBuildHelperArgv(
    const char* helperPath, const char* key, const char* value, char** argv, size_t argvSize);
int pmApply(const Config* cfg, const char* sysfsRoot, PowerSource src, bool dryRun);

#endif
