#include "powerctl/config.h"
#include "powerctl/log.h"
#include "powerctl/power.h"
#include "powerctl/status.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>

#define DEFAULT_SYSFS_ROOT "/sys"
#define DEFAULT_CONFIG_PATH "/etc/powerctl.conf"

static volatile sig_atomic_t gStopFlag;

static void handleStop(int signalNumber) {
    (void)signalNumber;
    gStopFlag = 1;
}

static void printUsage(const char* program) {
    fprintf(stderr,
            "usage: %s [--root DIR] [--config PATH] [--dry-run] [--verbose] <command>\n",
            program);
    fprintf(stderr, "commands: status, apply [ac|battery|auto], watch\n");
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

int main(int argc, char* argv[]) {
    const char* sysfsRoot = DEFAULT_SYSFS_ROOT;
    const char* configPath = DEFAULT_CONFIG_PATH;
    const char* command = NULL;
    const char* argument = NULL;
    bool dryRun = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--root") == 0 && i + 1 < argc) {
            sysfsRoot = argv[++i];
        } else if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
            configPath = argv[++i];
        } else if (strcmp(argv[i], "--dry-run") == 0) {
            dryRun = true;
        } else if (strcmp(argv[i], "--verbose") == 0) {
            logSetVerbose(true);
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printUsage(argv[0]);
            return 0;
        } else if (argv[i][0] == '-' && argv[i][1] != '\0') {
            printUsage(argv[0]);
            return 2;
        } else if (command == NULL) {
            command = argv[i];
        } else {
            argument = argv[i];
        }
    }

    if (command == NULL) {
        printUsage(argv[0]);
        return 2;
    }

    signal(SIGPIPE, SIG_IGN);

    Config cfg;
    configLoad(configPath, &cfg);

    if (strcmp(command, "status") == 0)
        return statusPrint(sysfsRoot, &cfg) == 0 ? 0 : 1;

    if (strcmp(command, "apply") == 0) {
        PowerSource source = parseSource(argument, sysfsRoot);
        if (source == POWER_UNKNOWN) {
            logError("cannot determine power source");
            return 1;
        }
        return powerApply(&cfg, source, dryRun) == 0 ? 0 : 1;
    }

    if (strcmp(command, "watch") == 0) {
        struct sigaction action;
        memset(&action, 0, sizeof action);
        action.sa_handler = handleStop;
        sigaction(SIGINT, &action, NULL);
        sigaction(SIGTERM, &action, NULL);
        return powerWatch(&cfg, sysfsRoot, &gStopFlag) == 0 ? 0 : 1;
    }

    logError("unknown command: %s", command);
    printUsage(argv[0]);
    return 2;
}
