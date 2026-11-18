#include "powerctl/sysfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "test.h"

static void joinPath(const char* base, const char* name, char* out, size_t outSize) {
    size_t baseLen = strlen(base);
    size_t nameLen = strlen(name);
    ASSERT_TRUE(baseLen + 1 + nameLen + 1 <= outSize);
    memcpy(out, base, baseLen);
    out[baseLen] = '/';
    memcpy(out + baseLen + 1, name, nameLen);
    out[baseLen + 1 + nameLen] = '\0';
}

static void testSysfsReadTrimsNewline(void) {
    char buf[32];
    ASSERT_INT_EQ(
        sysfsReadString("tests/fixtures/sys", "class/power_supply/ADP0/online", buf, sizeof buf),
        0);
    ASSERT_STR_EQ(buf, "1");
}

static void testSysfsExists(void) {
    ASSERT_TRUE(sysfsExists("tests/fixtures/sys", "class/power_supply/BAT0/capacity"));
    ASSERT_TRUE(sysfsExists("tests/fixtures/sys", "class/power_supply/BAT0"));
    ASSERT_FALSE(sysfsExists("tests/fixtures/sys", "class/power_supply/BAT0/missing"));
    ASSERT_FALSE(sysfsExists("tests/fixtures/empty", "class/power_supply/BAT0/capacity"));
}

static void testSysfsReadMissingFails(void) {
    char buf[32];
    ASSERT_INT_EQ(
        sysfsReadString("tests/fixtures/sys", "class/power_supply/BAT0/missing", buf, sizeof buf),
        -1);
}

static void testSysfsReadSmallBufferFails(void) {
    char small[8];
    ASSERT_INT_EQ(
        sysfsReadString(
            "tests/fixtures/sys", "class/power_supply/BAT0/charge_types", small, sizeof small),
        -1);
}

static void testSysfsWriteRoundTrip(void) {
    char dirTemplate[] = "/tmp/powerctl-test-XXXXXX";
    char* dir = mkdtemp(dirTemplate);
    ASSERT_TRUE(dir != NULL);
    if (dir == NULL)
        return;
    char buf[32];
    ASSERT_INT_EQ(sysfsWriteString(dir, "mode", "aggressive"), 0);
    ASSERT_INT_EQ(sysfsReadString(dir, "mode", buf, sizeof buf), 0);
    ASSERT_STR_EQ(buf, "aggressive");
    char path[256];
    joinPath(dir, "mode", path, sizeof path);
    unlink(path);
    rmdir(dir);
}

int main(void) {
    testSysfsReadTrimsNewline();
    testSysfsExists();
    testSysfsReadMissingFails();
    testSysfsReadSmallBufferFails();
    testSysfsWriteRoundTrip();
    return testReport("test_sysfs");
}
