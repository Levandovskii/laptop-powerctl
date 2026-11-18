#include "powerctl/log.h"

#include <stdarg.h>
#include <stdio.h>

static bool gVerbose;

void logSetVerbose(bool enabled) {
    gVerbose = enabled;
}

static void logEmit(const char* level, const char* fmt, va_list args) {
    fprintf(stderr, "powerctl: %s: ", level);
    vfprintf(stderr, fmt, args);
    fputc('\n', stderr);
}

void logInfo(const char* fmt, ...) {
    if (!gVerbose)
        return;
    va_list args;
    va_start(args, fmt);
    logEmit("info", fmt, args);
    va_end(args);
}

void logWarn(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    logEmit("warn", fmt, args);
    va_end(args);
}

void logError(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    logEmit("error", fmt, args);
    va_end(args);
}
