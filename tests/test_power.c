#include "powerctl/power.h"

#include <stdlib.h>
#include <string.h>

#include "powerctl/config.h"

#include "test.h"

typedef struct {
    const PowerSource* sources;
    int sourceCount;
    int sourceIndex;
    const char* const* profiles;
    int profileCount;
    int profileIndex;
    char current[CONFIG_PROFILE_LEN];
    int applyCount;
    int sleepCount;
    int failApply;
} FakeIo;

static PowerSource fakeReadSource(void* ctx) {
    FakeIo* fake = ctx;
    PowerSource source = fake->sources[fake->sourceIndex];
    if (fake->sourceIndex + 1 < fake->sourceCount)
        fake->sourceIndex++;
    return source;
}

static void copyText(char* dst, size_t dstSize, const char* value) {
    size_t len = strlen(value);
    if (len >= dstSize)
        len = dstSize - 1;
    memcpy(dst, value, len);
    dst[len] = '\0';
}

static int fakeReadProfile(void* ctx, char* buf, size_t bufSize) {
    FakeIo* fake = ctx;
    if (fake->profiles != NULL) {
        copyText(fake->current, sizeof fake->current, fake->profiles[fake->profileIndex]);
        if (fake->profileIndex + 1 < fake->profileCount)
            fake->profileIndex++;
    }
    copyText(buf, bufSize, fake->current);
    return 0;
}

static int fakeApply(void* ctx, const Config* cfg, PowerSource source) {
    FakeIo* fake = ctx;
    fake->applyCount++;
    if (fake->failApply != 0)
        return -1;
    copyText(fake->current, sizeof fake->current, powerProfileFor(cfg, source));
    return 0;
}

static void fakeSleep(void* ctx, int ms) {
    (void)ms;
    FakeIo* fake = ctx;
    fake->sleepCount++;
}

static void testPowerSourceAc(void) {
    ASSERT_INT_EQ(powerSourceOf("tests/fixtures/sys"), POWER_AC);
}

static void testPowerSourceBattery(void) {
    ASSERT_INT_EQ(powerSourceOf("tests/fixtures/sys_bat"), POWER_BATTERY);
}

static void testPowerSourceMissingIsUnknown(void) {
    ASSERT_INT_EQ(powerSourceOf("tests/fixtures/empty"), POWER_UNKNOWN);
}

static void testProfileChoice(void) {
    Config cfg;
    configDefaults(&cfg);
    ASSERT_STR_EQ(powerProfileFor(&cfg, POWER_AC), "balanced");
    ASSERT_STR_EQ(powerProfileFor(&cfg, POWER_BATTERY), "power-saver");
    ASSERT_STR_EQ(powerProfileFor(&cfg, POWER_UNKNOWN), "balanced");
}

static void testWatchAppliesOnTransition(void) {
    static const PowerSource sources[] = {
        POWER_AC, POWER_AC, POWER_BATTERY, POWER_BATTERY, POWER_AC};
    FakeIo fake = {0};
    fake.sources = sources;
    fake.sourceCount = 5;
    copyText(fake.current, sizeof fake.current, "balanced");
    Config cfg;
    configDefaults(&cfg);
    PowerWatchIo io = {
        .readSource = fakeReadSource,
        .readProfile = fakeReadProfile,
        .apply = fakeApply,
        .sleepMs = fakeSleep,
        .stopFlag = NULL,
        .ctx = &fake,
    };
    ASSERT_INT_EQ(powerWatchRun(&cfg, &io, 5), 0);
    ASSERT_INT_EQ(fake.applyCount, 3);
    ASSERT_STR_EQ(fake.current, "balanced");
    ASSERT_INT_EQ(fake.sleepCount, 5);
}

static void testWatchKeepsManualChange(void) {
    static const PowerSource sources[] = {POWER_AC, POWER_AC, POWER_AC};
    static const char* const profiles[] = {"performance"};
    FakeIo fake = {0};
    fake.sources = sources;
    fake.sourceCount = 3;
    fake.profiles = profiles;
    fake.profileCount = 1;
    copyText(fake.current, sizeof fake.current, "balanced");
    Config cfg;
    configDefaults(&cfg);
    PowerWatchIo io = {
        .readSource = fakeReadSource,
        .readProfile = fakeReadProfile,
        .apply = fakeApply,
        .sleepMs = fakeSleep,
        .stopFlag = NULL,
        .ctx = &fake,
    };
    ASSERT_INT_EQ(powerWatchRun(&cfg, &io, 3), 0);
    ASSERT_INT_EQ(fake.applyCount, 1);
    ASSERT_STR_EQ(fake.current, "performance");
}

static void testWatchDropsManualChangeOnTransition(void) {
    static const PowerSource sources[] = {POWER_AC, POWER_AC, POWER_BATTERY};
    static const char* const profiles[] = {"performance"};
    FakeIo fake = {0};
    fake.sources = sources;
    fake.sourceCount = 3;
    fake.profiles = profiles;
    fake.profileCount = 1;
    copyText(fake.current, sizeof fake.current, "balanced");
    Config cfg;
    configDefaults(&cfg);
    PowerWatchIo io = {
        .readSource = fakeReadSource,
        .readProfile = fakeReadProfile,
        .apply = fakeApply,
        .sleepMs = fakeSleep,
        .stopFlag = NULL,
        .ctx = &fake,
    };
    ASSERT_INT_EQ(powerWatchRun(&cfg, &io, 3), 0);
    ASSERT_INT_EQ(fake.applyCount, 2);
    ASSERT_STR_EQ(fake.current, "power-saver");
}

static void testWatchStopsOnFlag(void) {
    static const PowerSource sources[] = {POWER_AC, POWER_AC, POWER_AC};
    FakeIo fake = {0};
    fake.sources = sources;
    fake.sourceCount = 3;
    copyText(fake.current, sizeof fake.current, "balanced");
    Config cfg;
    configDefaults(&cfg);
    volatile sig_atomic_t stop = 1;
    PowerWatchIo io = {
        .readSource = fakeReadSource,
        .readProfile = fakeReadProfile,
        .apply = fakeApply,
        .sleepMs = fakeSleep,
        .stopFlag = &stop,
        .ctx = &fake,
    };
    ASSERT_INT_EQ(powerWatchRun(&cfg, &io, 3), 0);
    ASSERT_INT_EQ(fake.applyCount, 0);
    ASSERT_INT_EQ(fake.sleepCount, 0);
}

static void testWatchUnknownSourceSkips(void) {
    static const PowerSource sources[] = {POWER_UNKNOWN, POWER_UNKNOWN};
    FakeIo fake = {0};
    fake.sources = sources;
    fake.sourceCount = 2;
    Config cfg;
    configDefaults(&cfg);
    PowerWatchIo io = {
        .readSource = fakeReadSource,
        .readProfile = fakeReadProfile,
        .apply = fakeApply,
        .sleepMs = fakeSleep,
        .stopFlag = NULL,
        .ctx = &fake,
    };
    ASSERT_INT_EQ(powerWatchRun(&cfg, &io, 2), 0);
    ASSERT_INT_EQ(fake.applyCount, 0);
    ASSERT_INT_EQ(fake.sleepCount, 2);
}

static void testWatchBacksOffAfterFailure(void) {
    static const PowerSource sources[31] = {POWER_AC};
    static const char* const profiles[] = {"power-saver"};
    FakeIo fake = {0};
    fake.sources = sources;
    fake.sourceCount = 31;
    fake.profiles = profiles;
    fake.profileCount = 1;
    fake.failApply = 1;
    copyText(fake.current, sizeof fake.current, "power-saver");
    Config cfg;
    configDefaults(&cfg);
    PowerWatchIo io = {
        .readSource = fakeReadSource,
        .readProfile = fakeReadProfile,
        .apply = fakeApply,
        .sleepMs = fakeSleep,
        .stopFlag = NULL,
        .ctx = &fake,
    };
    ASSERT_INT_EQ(powerWatchRun(&cfg, &io, 31), 0);
    ASSERT_INT_EQ(fake.applyCount, 3);
}

static void testShouldUnloadGpu(void) {
    Config cfg;
    configDefaults(&cfg);
    ASSERT_TRUE(powerShouldUnloadGpu(&cfg, POWER_BATTERY, true));
    ASSERT_FALSE(powerShouldUnloadGpu(&cfg, POWER_AC, true));
    ASSERT_FALSE(powerShouldUnloadGpu(&cfg, POWER_BATTERY, false));
    cfg.gpuEco = 0;
    ASSERT_FALSE(powerShouldUnloadGpu(&cfg, POWER_BATTERY, true));
}

static void testApplyReportsProfileFailure(void) {
    unsetenv("NIRI_SOCKET");
    const char* savedPath = getenv("PATH");
    char pathCopy[1024];
    if (savedPath != NULL) {
        size_t len = strlen(savedPath);
        if (len >= sizeof pathCopy)
            len = sizeof pathCopy - 1;
        memcpy(pathCopy, savedPath, len);
        pathCopy[len] = '\0';
    } else {
        pathCopy[0] = '\0';
    }
    setenv("PATH", "/nonexistent", 1);
    Config cfg;
    configDefaults(&cfg);
    cfg.notify = 0;
    int result = powerApply(&cfg, "tests/fixtures/sys", POWER_AC, false);
    if (pathCopy[0] != '\0')
        setenv("PATH", pathCopy, 1);
    ASSERT_INT_EQ(result, -1);
}

int main(void) {
    testPowerSourceAc();
    testPowerSourceBattery();
    testPowerSourceMissingIsUnknown();
    testProfileChoice();
    testWatchAppliesOnTransition();
    testWatchKeepsManualChange();
    testWatchDropsManualChangeOnTransition();
    testWatchStopsOnFlag();
    testWatchUnknownSourceSkips();
    testWatchBacksOffAfterFailure();
    testShouldUnloadGpu();
    testApplyReportsProfileFailure();
    return testReport("test_power");
}
