#ifndef POWERCTL_DISPLAY_H
#define POWERCTL_DISPLAY_H

#include "powerctl/config.h"
#include "powerctl/power.h"

#include <stdbool.h>
#include <stddef.h>

#define DISPLAY_ARGV_LEN 8

int displayBuildModeArgv(const char* output, const char* mode, char** argv, size_t argvSize);
int displayBuildVrrArgv(const char* output, bool enabled, char** argv, size_t argvSize);
int displayApply(const Config* cfg, PowerSource src, bool dryRun);

#endif
