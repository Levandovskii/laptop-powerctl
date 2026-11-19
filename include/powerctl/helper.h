#ifndef POWERCTL_HELPER_H
#define POWERCTL_HELPER_H

#include "powerctl/gpu.h"

#include <stdbool.h>

bool helperCallerAllowed(void);
int helperGpuOff(const GpuPaths* paths);
int helperGpuOn(const GpuPaths* paths);

#endif
