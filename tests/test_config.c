#include "powerctl/config.h"

#include "test.h"

static void testConfigDefaults(void) {
    Config cfg;
    ASSERT_INT_EQ(configLoad("/nonexistent/powerctl.conf", &cfg), 0);
    ASSERT_STR_EQ(cfg.acProfile, "balanced");
    ASSERT_STR_EQ(cfg.batteryProfile, "power-saver");
    ASSERT_STR_EQ(cfg.outputName, "eDP-1");
    ASSERT_STR_EQ(cfg.acMode, "2560x1600@165.019");
    ASSERT_STR_EQ(cfg.batteryMode, "2560x1600@60.008");
    ASSERT_INT_EQ(cfg.acVrr, 1);
    ASSERT_INT_EQ(cfg.batteryVrr, 0);
    ASSERT_INT_EQ(cfg.gpuEco, 1);
    ASSERT_INT_EQ(cfg.chargeTarget, 0);
    ASSERT_INT_EQ(cfg.notify, 1);
    ASSERT_INT_EQ(cfg.pollIntervalMs, 2000);
}

static void testConfigOverrides(void) {
    Config cfg;
    ASSERT_INT_EQ(configLoad("tests/fixtures/powerctl.conf", &cfg), 0);
    ASSERT_STR_EQ(cfg.acProfile, "performance");
    ASSERT_STR_EQ(cfg.batteryProfile, "power-saver");
    ASSERT_INT_EQ(cfg.gpuEco, 1);
    ASSERT_INT_EQ(cfg.chargeTarget, 0);
    ASSERT_INT_EQ(cfg.pollIntervalMs, 1500);
}

static void testConfigKeepsDefaultsForMissingKeys(void) {
    Config cfg;
    ASSERT_INT_EQ(configLoad("tests/fixtures/powerctl_partial.conf", &cfg), 0);
    ASSERT_STR_EQ(cfg.outputName, "eDP-1");
    ASSERT_STR_EQ(cfg.batteryMode, "2560x1600@60.008");
    ASSERT_INT_EQ(cfg.wifiPowerSave, 0);
}

static void testConfigClampsPollInterval(void) {
    Config cfg;
    ASSERT_INT_EQ(configLoad("tests/fixtures/powerctl_zero.conf", &cfg), 0);
    ASSERT_INT_EQ(cfg.pollIntervalMs, 200);
}

int main(void) {
    testConfigDefaults();
    testConfigOverrides();
    testConfigKeepsDefaultsForMissingKeys();
    testConfigClampsPollInterval();
    return testReport("test_config");
}
