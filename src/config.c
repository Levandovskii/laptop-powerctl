#include "powerctl/config.h"

#include "powerctl/log.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copyValue(char* dst, size_t dstSize, const char* value) {
    if (dstSize == 0)
        return;
    size_t len = strlen(value);
    if (len >= dstSize)
        len = dstSize - 1;
    memcpy(dst, value, len);
    dst[len] = '\0';
}

static void trim(char* text) {
    char* start = text;
    while (*start != '\0' && isspace((unsigned char)*start))
        start++;
    if (start != text)
        memmove(text, start, strlen(start) + 1);
    size_t len = strlen(text);
    while (len > 0 && isspace((unsigned char)text[len - 1]))
        text[--len] = '\0';
}

static int parseInt(const char* value, int fallback) {
    char* end = NULL;
    long parsed = strtol(value, &end, 10);
    if (end == value)
        return fallback;
    return (int)parsed;
}

void configDefaults(Config* out) {
    memset(out, 0, sizeof *out);
    copyValue(out->acProfile, sizeof out->acProfile, "balanced");
    copyValue(out->batteryProfile, sizeof out->batteryProfile, "power-saver");
    copyValue(out->outputName, sizeof out->outputName, "eDP-1");
    copyValue(out->acMode, sizeof out->acMode, "2560x1600@165.019");
    copyValue(out->batteryMode, sizeof out->batteryMode, "2560x1600@60.008");
    out->acVrr = 1;
    out->batteryVrr = 0;
    out->gpuEco = 1;
    out->chargeTarget = 0;
    out->audioPowerSave = 1;
    out->usbAutosuspend = 0;
    out->wifiPowerSave = 0;
    out->notify = 1;
    out->pollIntervalMs = 2000;
}

static bool applyKey(Config* out, const char* key, const char* value) {
    if (strcmp(key, "AC_PROFILE") == 0)
        copyValue(out->acProfile, sizeof out->acProfile, value);
    else if (strcmp(key, "BATTERY_PROFILE") == 0)
        copyValue(out->batteryProfile, sizeof out->batteryProfile, value);
    else if (strcmp(key, "OUTPUT_NAME") == 0)
        copyValue(out->outputName, sizeof out->outputName, value);
    else if (strcmp(key, "AC_MODE") == 0)
        copyValue(out->acMode, sizeof out->acMode, value);
    else if (strcmp(key, "BATTERY_MODE") == 0)
        copyValue(out->batteryMode, sizeof out->batteryMode, value);
    else if (strcmp(key, "AC_VRR") == 0)
        out->acVrr = parseInt(value, out->acVrr);
    else if (strcmp(key, "BATTERY_VRR") == 0)
        out->batteryVrr = parseInt(value, out->batteryVrr);
    else if (strcmp(key, "GPU_ECO") == 0)
        out->gpuEco = parseInt(value, out->gpuEco);
    else if (strcmp(key, "CHARGE_TARGET") == 0)
        out->chargeTarget = parseInt(value, out->chargeTarget);
    else if (strcmp(key, "AUDIO_POWER_SAVE") == 0)
        out->audioPowerSave = parseInt(value, out->audioPowerSave);
    else if (strcmp(key, "USB_AUTOSUSPEND") == 0)
        out->usbAutosuspend = parseInt(value, out->usbAutosuspend);
    else if (strcmp(key, "WIFI_POWER_SAVE") == 0)
        out->wifiPowerSave = parseInt(value, out->wifiPowerSave);
    else if (strcmp(key, "NOTIFY") == 0)
        out->notify = parseInt(value, out->notify);
    else if (strcmp(key, "POLL_INTERVAL_MS") == 0)
        out->pollIntervalMs = parseInt(value, out->pollIntervalMs);
    else
        return false;
    return true;
}

int configLoad(const char* path, Config* out) {
    configDefaults(out);
    FILE* file = fopen(path, "r");
    if (file == NULL)
        return 0;
    char line[CONFIG_LINE_LEN];
    while (fgets(line, sizeof line, file) != NULL) {
        char* comment = strchr(line, '#');
        if (comment != NULL)
            *comment = '\0';
        char* separator = strchr(line, '=');
        if (separator == NULL)
            continue;
        *separator = '\0';
        char* key = line;
        char* value = separator + 1;
        trim(key);
        trim(value);
        if (*key == '\0')
            continue;
        if (!applyKey(out, key, value))
            logWarn("unknown config key: %s", key);
    }
    fclose(file);
    if (out->pollIntervalMs < CONFIG_MIN_POLL_MS)
        out->pollIntervalMs = CONFIG_MIN_POLL_MS;
    return 0;
}
