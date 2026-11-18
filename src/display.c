#include "powerctl/display.h"

#include "powerctl/exec.h"
#include "powerctl/log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char* displayModeFor(const Config* cfg, PowerSource src) {
    return src == POWER_BATTERY ? cfg->batteryMode : cfg->acMode;
}

static int displayVrrFor(const Config* cfg, PowerSource src) {
    return src == POWER_BATTERY ? cfg->batteryVrr : cfg->acVrr;
}

static void displayPrintArgv(const char* prefix, char* const argv[]) {
    printf("%s", prefix);
    for (size_t i = 0; argv[i] != NULL; i++)
        printf(" %s", argv[i]);
    printf("\n");
}

int displayBuildModeArgv(const char* output, const char* mode, char** argv, size_t argvSize) {
    if (argvSize < 7)
        return -1;
    argv[0] = (char*)"niri";
    argv[1] = (char*)"msg";
    argv[2] = (char*)"output";
    argv[3] = (char*)output;
    argv[4] = (char*)"mode";
    argv[5] = (char*)mode;
    argv[6] = NULL;
    return 0;
}

int displayBuildVrrArgv(const char* output, bool enabled, char** argv, size_t argvSize) {
    if (argvSize < 7)
        return -1;
    argv[0] = (char*)"niri";
    argv[1] = (char*)"msg";
    argv[2] = (char*)"output";
    argv[3] = (char*)output;
    argv[4] = (char*)"vrr";
    argv[5] = (char*)(enabled ? "on" : "off");
    argv[6] = NULL;
    return 0;
}

int displayApply(const Config* cfg, PowerSource src, bool dryRun) {
    if (getenv("NIRI_SOCKET") == NULL) {
        logWarn("NIRI_SOCKET is not set, skipping display changes");
        return 0;
    }
    if (cfg->outputName[0] == '\0') {
        logWarn("output name is empty, skipping display changes");
        return 0;
    }
    char* modeArgv[DISPLAY_ARGV_LEN] = {0};
    char* vrrArgv[DISPLAY_ARGV_LEN] = {0};
    if (displayBuildModeArgv(
            cfg->outputName, displayModeFor(cfg, src), modeArgv, DISPLAY_ARGV_LEN) != 0 ||
        displayBuildVrrArgv(
            cfg->outputName, displayVrrFor(cfg, src) != 0, vrrArgv, DISPLAY_ARGV_LEN) != 0) {
        logWarn("cannot build niri arguments, skipping display changes");
        return 0;
    }
    if (dryRun) {
        displayPrintArgv("would run:", modeArgv);
        displayPrintArgv("would run:", vrrArgv);
        return 0;
    }
    if (commandRun(modeArgv, EXEC_TIMEOUT_MS) != 0)
        logWarn("failed to set display mode: %s", displayModeFor(cfg, src));
    else
        logInfo("display mode set to %s", displayModeFor(cfg, src));
    if (commandRun(vrrArgv, EXEC_TIMEOUT_MS) != 0)
        logWarn("failed to set variable refresh rate");
    return 0;
}
