#include "powerctl/status.h"

#include "powerctl/sysfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STATUS_LINE_LEN 128
#define STATUS_COMMAND_LEN 256

static void stripTrailing(char* text) {
    size_t len = strlen(text);
    while (len > 0 && (text[len - 1] == '\n' || text[len - 1] == '\r' || text[len - 1] == ' '))
        text[--len] = '\0';
}

static int runFirstLine(const char* command, char* buf, size_t bufSize) {
    FILE* pipe = popen(command, "r");
    if (pipe == NULL)
        return -1;
    char* result = fgets(buf, (int)bufSize, pipe);
    pclose(pipe);
    if (result == NULL)
        return -1;
    stripTrailing(buf);
    return 0;
}

static int runMatchingValue(const char* command, const char* needle, char* buf, size_t bufSize) {
    FILE* pipe = popen(command, "r");
    if (pipe == NULL)
        return -1;
    char line[STATUS_COMMAND_LEN];
    int found = -1;
    while (fgets(line, sizeof line, pipe) != NULL) {
        char* match = strstr(line, needle);
        if (match == NULL)
            continue;
        match += strlen(needle);
        while (*match == ' ')
            match++;
        size_t len = strlen(match);
        if (len >= bufSize)
            len = bufSize - 1;
        memcpy(buf, match, len);
        buf[len] = '\0';
        stripTrailing(buf);
        found = 0;
        break;
    }
    pclose(pipe);
    return found;
}

static int readInt(const char* sysfsRoot, const char* relPath, int* out) {
    char value[STATUS_LINE_LEN];
    if (sysfsReadString(sysfsRoot, relPath, value, sizeof value) != 0)
        return -1;
    char* end = NULL;
    long parsed = strtol(value, &end, 10);
    if (end == value)
        return -1;
    *out = (int)parsed;
    return 0;
}

int statusPrint(const char* sysfsRoot, const Config* cfg) {
    (void)cfg;
    char value[STATUS_LINE_LEN];

    if (sysfsReadString(sysfsRoot, "class/power_supply/ADP0/online", value, sizeof value) == 0)
        printf("source: %s\n", strcmp(value, "1") == 0 ? "ac" : "battery");
    else
        printf("source: unknown\n");

    if (sysfsReadString(sysfsRoot, "class/power_supply/BAT0/capacity", value, sizeof value) == 0)
        printf("capacity: %s\n", value);
    else
        printf("capacity: unknown\n");

    if (sysfsReadString(sysfsRoot, "class/power_supply/BAT0/status", value, sizeof value) == 0)
        printf("state: %s\n", value);
    else
        printf("state: unknown\n");

    if (runFirstLine("powerprofilesctl get 2>/dev/null", value, sizeof value) == 0)
        printf("profile: %s\n", value);
    else
        printf("profile: unknown\n");

    int refcnt = 0;
    if (readInt(sysfsRoot, "module/nvidia_drm/refcnt", &refcnt) == 0)
        printf("drm: loaded (refcnt %d)\n", refcnt);
    else
        printf("drm: unloaded\n");

    if (sysfsReadString(sysfsRoot, "class/power_supply/BAT0/charge_types", value, sizeof value) ==
        0)
        printf("charge_types: %s\n", value);
    else
        printf("charge_types: absent\n");

    if (runMatchingValue("niri msg outputs 2>/dev/null", "Current mode:", value, sizeof value) == 0)
        printf("mode: %s\n", value);
    else
        printf("mode: unknown\n");

    return 0;
}
