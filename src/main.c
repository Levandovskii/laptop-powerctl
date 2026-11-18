#include "powerctl/config.h"
#include "powerctl/log.h"
#include "powerctl/status.h"

#include <stdio.h>
#include <string.h>

#define DEFAULT_SYSFS_ROOT "/sys"
#define DEFAULT_CONFIG_PATH "/etc/powerctl.conf"

static void printUsage(const char* program) {
    fprintf(stderr,
            "usage: %s [--root DIR] [--config PATH] [--dry-run] [--verbose] <command>\n",
            program);
    fprintf(stderr, "commands: status\n");
}

int main(int argc, char* argv[]) {
    const char* sysfsRoot = DEFAULT_SYSFS_ROOT;
    const char* configPath = DEFAULT_CONFIG_PATH;
    bool dryRun = false;
    const char* command = NULL;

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
        } else {
            command = argv[i];
        }
    }

    (void)dryRun;

    if (command == NULL) {
        printUsage(argv[0]);
        return 2;
    }

    if (strcmp(command, "status") != 0) {
        logError("unknown command: %s", command);
        printUsage(argv[0]);
        return 2;
    }

    Config cfg;
    configLoad(configPath, &cfg);
    return statusPrint(sysfsRoot, &cfg) == 0 ? 0 : 1;
}
