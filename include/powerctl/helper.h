#ifndef POWERCTL_HELPER_H
#define POWERCTL_HELPER_H

#include "powerctl/gpu.h"

#include <stdbool.h>

bool helperCallerAllowed(void);
int helperGpuOff(const GpuPaths* paths);
int helperGpuOn(const GpuPaths* paths);
int helperPmSet(const char* sysfsRoot, const char* key, const char* value);
int helperUsbAutosuspend(const char* sysfsRoot, const char* value);

#endif
