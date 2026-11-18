#include "powerctl/notify.h"

#include "powerctl/exec.h"
#include "powerctl/log.h"

#include <stdbool.h>

int notifyBuildArgv(const char* summary, const char* body, char** argv, size_t argvSize) {
    if (argvSize < 6)
        return -1;
    argv[0] = (char*)"noctalia";
    argv[1] = (char*)"msg";
    argv[2] = (char*)"notification-show";
    argv[3] = (char*)summary;
    argv[4] = (char*)body;
    argv[5] = NULL;
    return 0;
}

int notifySend(const char* summary, const char* body) {
    char* argv[NOTIFY_ARGV_LEN] = {0};
    if (notifyBuildArgv(summary, body, argv, NOTIFY_ARGV_LEN) != 0)
        return -1;
    if (commandExists("noctalia") && commandRun(argv, EXEC_TIMEOUT_MS) == 0)
        return 0;
    char* fallback[NOTIFY_ARGV_LEN] = {0};
    fallback[0] = (char*)"notify-send";
    fallback[1] = (char*)summary;
    fallback[2] = (char*)body;
    fallback[3] = NULL;
    if (!commandExists("notify-send")) {
        logWarn("no notification tool available");
        return -1;
    }
    if (commandRun(fallback, EXEC_TIMEOUT_MS) != 0) {
        logWarn("notification failed: %s", summary);
        return -1;
    }
    return 0;
}
