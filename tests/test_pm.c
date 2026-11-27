#include "powerctl/pm.h"

#include "powerctl/config.h"

#include "test.h"

static void testValueForAcAndBattery(void) {
    Config cfg;
    configDefaults(&cfg);
    ASSERT_STR_EQ(pmValueFor("audio_power_save", &cfg, POWER_AC), "0");
    ASSERT_STR_EQ(pmValueFor("audio_power_save", &cfg, POWER_BATTERY), "1");
    ASSERT_TRUE(pmValueFor("wifi_power_save", &cfg, POWER_BATTERY) == NULL);
    cfg.wifiPowerSave = 1;
    ASSERT_STR_EQ(pmValueFor("wifi_power_save", &cfg, POWER_BATTERY), "Y");
    ASSERT_STR_EQ(pmValueFor("wifi_power_save", &cfg, POWER_AC), "N");
    ASSERT_STR_EQ(pmValueFor("usb_charging", &cfg, POWER_BATTERY), "0");
    ASSERT_STR_EQ(pmValueFor("usb_charging", &cfg, POWER_AC), "1");
    ASSERT_TRUE(pmValueFor("usb_autosuspend", &cfg, POWER_BATTERY) == NULL);
    cfg.usbAutosuspend = 1;
    ASSERT_STR_EQ(pmValueFor("usb_autosuspend", &cfg, POWER_BATTERY), "auto");
    ASSERT_STR_EQ(pmValueFor("usb_autosuspend", &cfg, POWER_AC), "on");
}

static void testValueForUnknownKey(void) {
    Config cfg;
    configDefaults(&cfg);
    ASSERT_TRUE(pmValueFor("nope", &cfg, POWER_AC) == NULL);
}

static void testValueAllowed(void) {
    ASSERT_TRUE(pmValueAllowed("audio_power_save", "1"));
    ASSERT_FALSE(pmValueAllowed("audio_power_save", "10"));
    ASSERT_FALSE(pmValueAllowed("audio_power_save", "abc"));
    ASSERT_TRUE(pmValueAllowed("wifi_power_save", "Y"));
    ASSERT_FALSE(pmValueAllowed("wifi_power_save", "y"));
    ASSERT_TRUE(pmValueAllowed("usb_charging", "0"));
    ASSERT_FALSE(pmValueAllowed("usb_charging", "2"));
    ASSERT_TRUE(pmValueAllowed("usb_autosuspend", "auto"));
    ASSERT_FALSE(pmValueAllowed("usb_autosuspend", "off"));
    ASSERT_FALSE(pmValueAllowed("unknown", "1"));
}

static void testSysfsPaths(void) {
    ASSERT_STR_EQ(pmSysfsPath("audio_power_save"), "module/snd_hda_intel/parameters/power_save");
    ASSERT_STR_EQ(pmSysfsPath("wifi_power_save"), "module/iwlwifi/parameters/power_save");
    ASSERT_STR_EQ(pmSysfsPath("usb_charging"), "bus/platform/devices/VPC2004:00/usb_charging");
    ASSERT_STR_EQ(pmSysfsPath("usb_autosuspend"), "bus/usb/devices");
    ASSERT_TRUE(pmSysfsPath("unknown") == NULL);
}

static void testKnobAvailability(void) {
    ASSERT_TRUE(pmKnobAvailable("tests/fixtures/sys_pm", "audio_power_save"));
    ASSERT_FALSE(pmKnobAvailable("tests/fixtures/sys_pm", "usb_charging"));
    ASSERT_FALSE(pmKnobAvailable("tests/fixtures/sys_pm", "unknown"));
}

static void testHelperArgv(void) {
    char* argv[5] = {0};
    ASSERT_INT_EQ(
        pmBuildHelperArgv("/usr/local/bin/powerctl-helper", "audio_power_save", "1", argv, 5), 0);
    ASSERT_STR_EQ(argv[0], "/usr/local/bin/powerctl-helper");
    ASSERT_STR_EQ(argv[1], "pm-set");
    ASSERT_STR_EQ(argv[2], "audio_power_save");
    ASSERT_STR_EQ(argv[3], "1");
    ASSERT_TRUE(argv[4] == NULL);
    ASSERT_INT_EQ(pmBuildHelperArgv("h", "k", "v", argv, 4), -1);
}

static void testKnobsTable(void) {
    size_t count = 0;
    const PmKnob* knobs = pmKnobs(&count);
    ASSERT_INT_EQ(count, 3);
    ASSERT_STR_EQ(knobs[0].key, "audio_power_save");
    ASSERT_STR_EQ(knobs[1].key, "wifi_power_save");
    ASSERT_STR_EQ(knobs[2].key, "usb_charging");
}

int main(void) {
    testValueForAcAndBattery();
    testValueForUnknownKey();
    testValueAllowed();
    testSysfsPaths();
    testKnobAvailability();
    testHelperArgv();
    testKnobsTable();
    return testReport("test_pm");
}
