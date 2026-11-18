#ifndef POWERCTL_CONFIG_H
#define POWERCTL_CONFIG_H

#include <stddef.h>

#define CONFIG_PROFILE_LEN 32
#define CONFIG_OUTPUT_LEN 32
#define CONFIG_MODE_LEN 48
#define CONFIG_LINE_LEN 256
#define CONFIG_MIN_POLL_MS 200

typedef struct {
    char acProfile[CONFIG_PROFILE_LEN];
    char batteryProfile[CONFIG_PROFILE_LEN];
    char outputName[CONFIG_OUTPUT_LEN];
    char acMode[CONFIG_MODE_LEN];
    char batteryMode[CONFIG_MODE_LEN];
    int acVrr;
    int batteryVrr;
    int gpuEco;
    int chargeTarget;
    int audioPowerSave;
    int usbAutosuspend;
    int wifiPowerSave;
    int notify;
    int pollIntervalMs;
} Config;

void configDefaults(Config* out);
int configLoad(const char* path, Config* out);

#endif
