#ifndef POWERCTL_LOG_H
#define POWERCTL_LOG_H

#include <stdbool.h>

void logSetVerbose(bool enabled);
void logInfo(const char* fmt, ...);
void logWarn(const char* fmt, ...);
void logError(const char* fmt, ...);

#endif
