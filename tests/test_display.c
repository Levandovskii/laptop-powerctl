#include "powerctl/display.h"
#include "powerctl/notify.h"

#include <stdlib.h>

#include "test.h"

static void testModeArgv(void) {
    char* argv[DISPLAY_ARGV_LEN] = {0};
    ASSERT_INT_EQ(displayBuildModeArgv("eDP-1", "2560x1600@60.008", argv, DISPLAY_ARGV_LEN), 0);
    ASSERT_STR_EQ(argv[0], "niri");
    ASSERT_STR_EQ(argv[1], "msg");
    ASSERT_STR_EQ(argv[2], "output");
    ASSERT_STR_EQ(argv[3], "eDP-1");
    ASSERT_STR_EQ(argv[4], "mode");
    ASSERT_STR_EQ(argv[5], "2560x1600@60.008");
    ASSERT_TRUE(argv[6] == NULL);
}

static void testVrrArgv(void) {
    char* argv[DISPLAY_ARGV_LEN] = {0};
    ASSERT_INT_EQ(displayBuildVrrArgv("eDP-1", false, argv, DISPLAY_ARGV_LEN), 0);
    ASSERT_STR_EQ(argv[4], "vrr");
    ASSERT_STR_EQ(argv[5], "off");
    ASSERT_INT_EQ(displayBuildVrrArgv("eDP-1", true, argv, DISPLAY_ARGV_LEN), 0);
    ASSERT_STR_EQ(argv[5], "on");
}

static void testArgvTooSmall(void) {
    char* argv[DISPLAY_ARGV_LEN] = {0};
    ASSERT_INT_EQ(displayBuildModeArgv("eDP-1", "auto", argv, 5), -1);
    ASSERT_INT_EQ(displayBuildVrrArgv("eDP-1", true, argv, 5), -1);
}

static void testNotifyArgv(void) {
    char* argv[NOTIFY_ARGV_LEN] = {0};
    ASSERT_INT_EQ(notifyBuildArgv("Power: battery", "profile=power-saver", argv, NOTIFY_ARGV_LEN),
                  0);
    ASSERT_STR_EQ(argv[0], "noctalia");
    ASSERT_STR_EQ(argv[1], "msg");
    ASSERT_STR_EQ(argv[2], "notification-show");
    ASSERT_STR_EQ(argv[3], "Power: battery");
    ASSERT_STR_EQ(argv[4], "profile=power-saver");
    ASSERT_TRUE(argv[5] == NULL);
    ASSERT_INT_EQ(notifyBuildArgv("a", "b", argv, 4), -1);
}

static void testDisplayWithoutSocketIsNoop(void) {
    unsetenv("NIRI_SOCKET");
    Config cfg;
    configDefaults(&cfg);
    ASSERT_INT_EQ(displayApply(&cfg, POWER_BATTERY, true), 0);
}

int main(void) {
    testModeArgv();
    testVrrArgv();
    testArgvTooSmall();
    testNotifyArgv();
    testDisplayWithoutSocketIsNoop();
    return testReport("test_display");
}
