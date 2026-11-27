#include "powerctl/pm.h"

#include "powerctl/exec.h"
#include "powerctl/log.h"
#include "powerctl/sysfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PM_KEY_AUDIO "audio_power_save"
#define PM_KEY_WIFI "wifi_power_save"
#define PM_KEY_USB_CHARGING "usb_charging"
#define PM_KEY_USB_AUTOSUSPEND "usb_autosuspend"

static const PmKnob PM_KNOBS[] = {
    {PM_KEY_AUDIO, "module/snd_hda_intel/parameters/power_save"},
    {PM_KEY_WIFI, "module/iwlwifi/parameters/power_save"},
    {PM_KEY_USB_CHARGING, "bus/platform/devices/VPC2004:00/usb_charging"},
};

const PmKnob* pmKnobs(size_t* count) {
    if (count != NULL)
        *count = sizeof PM_KNOBS / sizeof PM_KNOBS[0];
    return PM_KNOBS;
}

const char* pmSysfsPath(const char* key) {
    for (size_t i = 0; i < sizeof PM_KNOBS / sizeof PM_KNOBS[0]; i++) {
        if (strcmp(PM_KNOBS[i].key, key) == 0)
            return PM_KNOBS[i].sysfsPath;
    }
    if (strcmp(key, PM_KEY_USB_AUTOSUSPEND) == 0)
        return "bus/usb/devices";
    return NULL;
}

static bool isDigits(const char* value, size_t maxLength) {
    size_t length = strlen(value);
    if (length == 0 || length > maxLength)
        return false;
    for (size_t i = 0; i < length; i++) {
        if (value[i] < '0' || value[i] > '9')
            return false;
    }
    return true;
}

bool pmValueAllowed(const char* key, const char* value) {
    if (strcmp(key, PM_KEY_AUDIO) == 0)
        return isDigits(value, 1);
    if (strcmp(key, PM_KEY_WIFI) == 0)
        return strcmp(value, "Y") == 0 || strcmp(value, "N") == 0;
    if (strcmp(key, PM_KEY_USB_CHARGING) == 0)
        return strcmp(value, "0") == 0 || strcmp(value, "1") == 0;
    if (strcmp(key, PM_KEY_USB_AUTOSUSPEND) == 0)
        return strcmp(value, "auto") == 0 || strcmp(value, "on") == 0;
    return false;
}

const char* pmValueFor(const char* key, const Config* cfg, PowerSource src) {
    bool onBattery = src == POWER_BATTERY;
    if (strcmp(key, PM_KEY_AUDIO) == 0)
        return cfg->audioPowerSave == 0 ? NULL : (onBattery ? "1" : "0");
    if (strcmp(key, PM_KEY_WIFI) == 0)
        return cfg->wifiPowerSave == 0 ? NULL : (onBattery ? "Y" : "N");
    if (strcmp(key, PM_KEY_USB_CHARGING) == 0)
        return onBattery ? "0" : "1";
    if (strcmp(key, PM_KEY_USB_AUTOSUSPEND) == 0)
        return cfg->usbAutosuspend == 0 ? NULL : (onBattery ? "auto" : "on");
    return NULL;
}

bool pmKnobAvailable(const char* sysfsRoot, const char* key) {
    const char* path = pmSysfsPath(key);
    if (path == NULL)
        return false;
    if (strcmp(key, PM_KEY_USB_AUTOSUSPEND) == 0)
        return sysfsExists(sysfsRoot, "bus/usb/devices");
    return sysfsExists(sysfsRoot, path);
}

int pmBuildHelperArgv(
    const char* helperPath, const char* key, const char* value, char** argv, size_t argvSize) {
    if (argvSize < 5)
        return -1;
    argv[0] = (char*)helperPath;
    argv[1] = (char*)"pm-set";
    argv[2] = (char*)key;
    argv[3] = (char*)value;
    argv[4] = NULL;
    return 0;
}

static const char* pmHelperPath(void) {
    const char* override = getenv(PM_HELPER_ENV);
    if (override != NULL && override[0] != '\0')
        return override;
    return PM_HELPER_DEFAULT;
}

int pmApply(const Config* cfg, const char* sysfsRoot, PowerSource src, bool dryRun) {
    const char* helper = pmHelperPath();
    size_t count = 0;
    const PmKnob* knobs = pmKnobs(&count);
    for (size_t i = 0; i < count; i++) {
        const char* value = pmValueFor(knobs[i].key, cfg, src);
        if (value == NULL)
            continue;
        if (!pmKnobAvailable(sysfsRoot, knobs[i].key)) {
            logInfo("skipping %s: sysfs path is absent", knobs[i].key);
            continue;
        }
        char* argv[5] = {0};
        if (pmBuildHelperArgv(helper, knobs[i].key, value, argv, 5) != 0)
            continue;
        if (dryRun) {
            printf("would run: %s %s %s %s\n", argv[0], argv[1], argv[2], argv[3]);
            continue;
        }
        if (commandRunInherit(argv, EXEC_TIMEOUT_MS) != 0)
            logWarn("failed to set %s=%s", knobs[i].key, value);
    }
    const char* usbValue = pmValueFor(PM_KEY_USB_AUTOSUSPEND, cfg, src);
    if (usbValue != NULL && pmKnobAvailable(sysfsRoot, PM_KEY_USB_AUTOSUSPEND)) {
        char* argv[4] = {0};
        argv[0] = (char*)helper;
        argv[1] = (char*)"usb-autosuspend";
        argv[2] = (char*)usbValue;
        argv[3] = NULL;
        if (dryRun)
            printf("would run: %s %s %s\n", argv[0], argv[1], argv[2]);
        else if (commandRunInherit(argv, EXEC_TIMEOUT_MS) != 0)
            logWarn("failed to set usb autosuspend=%s", usbValue);
    }
    return 0;
}
