#include "powerctl/gpu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "test.h"

typedef struct {
    char dir[128];
    char pin[160];
} PinFixture;

static int pinFixtureInit(PinFixture* fixture) {
    char template[] = "/tmp/powerctl-gpu-XXXXXX";
    char* dir = mkdtemp(template);
    if (dir == NULL)
        return -1;
    size_t dirLen = strlen(dir);
    if (dirLen + 1 > sizeof fixture->dir || dirLen + 1 + 8 > sizeof fixture->pin) {
        rmdir(dir);
        return -1;
    }
    memcpy(fixture->dir, dir, dirLen + 1);
    memcpy(fixture->pin, dir, dirLen);
    fixture->pin[dirLen] = '/';
    memcpy(fixture->pin + dirLen + 1, "gpu.pin", 8);
    return 0;
}

static void pinFixtureCleanup(const PinFixture* fixture) {
    unlink(fixture->pin);
    rmdir(fixture->dir);
}

static void testStateLoaded(void) {
    GpuPaths paths = {"tests/fixtures/sys_mod_loaded", "tests/fixtures/proc_empty", "/tmp/x", "h"};
    ASSERT_INT_EQ(gpuStateOf(&paths), GPU_LOADED);
}

static void testStateUnloaded(void) {
    GpuPaths paths = {"tests/fixtures/sys_mod_empty", "tests/fixtures/proc_empty", "/tmp/x", "h"};
    ASSERT_INT_EQ(gpuStateOf(&paths), GPU_UNLOADED);
}

static void testStateUnknown(void) {
    GpuPaths paths = {"tests/fixtures/not_a_sysfs", "tests/fixtures/proc_empty", "/tmp/x", "h"};
    ASSERT_INT_EQ(gpuStateOf(&paths), GPU_UNKNOWN);
}

static void testBusyDescribe(void) {
    GpuPaths paths = {"tests/fixtures/sys_mod_loaded", "tests/fixtures/proc_busy", "/tmp/x", "h"};
    char busy[64];
    ASSERT_INT_EQ(gpuBusyDescribe(&paths, busy, sizeof busy), 1);
    ASSERT_STR_EQ(busy, "1234");
    ASSERT_INT_EQ(gpuBusyCount(&paths), 1);
}

static void testBusyEmpty(void) {
    GpuPaths paths = {"tests/fixtures/sys_mod_loaded", "tests/fixtures/proc_empty", "/tmp/x", "h"};
    ASSERT_INT_EQ(gpuBusyCount(&paths), 0);
}

static void testPinLifecycle(void) {
    PinFixture fixture = {0};
    ASSERT_INT_EQ(pinFixtureInit(&fixture), 0);
    GpuPaths paths = {
        "tests/fixtures/sys_mod_loaded", "tests/fixtures/proc_empty", fixture.pin, "h"};
    ASSERT_FALSE(gpuPinned(&paths));
    ASSERT_INT_EQ(gpuPinWrite(&paths, true), 0);
    ASSERT_TRUE(gpuPinned(&paths));
    ASSERT_INT_EQ(gpuPinWrite(&paths, false), 0);
    ASSERT_FALSE(gpuPinned(&paths));
    pinFixtureCleanup(&fixture);
}

static void testStalePinIsIgnored(void) {
    PinFixture fixture = {0};
    ASSERT_INT_EQ(pinFixtureInit(&fixture), 0);
    GpuPaths paths = {
        "tests/fixtures/sys_mod_loaded", "tests/fixtures/proc_empty", fixture.pin, "h"};
    FILE* file = fopen(fixture.pin, "w");
    ASSERT_TRUE(file != NULL);
    if (file != NULL) {
        fprintf(file, "999999\n");
        fclose(file);
    }
    ASSERT_FALSE(gpuPinned(&paths));
    ASSERT_TRUE(access(fixture.pin, F_OK) != 0);
    pinFixtureCleanup(&fixture);
}

static void testUnloadRefusedWhenPinned(void) {
    PinFixture fixture = {0};
    ASSERT_INT_EQ(pinFixtureInit(&fixture), 0);
    GpuPaths paths = {
        "tests/fixtures/sys_mod_loaded", "tests/fixtures/proc_empty", fixture.pin, "h"};
    ASSERT_INT_EQ(gpuPinWrite(&paths, true), 0);
    ASSERT_INT_EQ(gpuUnload(&paths, true), -1);
    gpuPinWrite(&paths, false);
    pinFixtureCleanup(&fixture);
}

static void testUnloadRefusedWhenBusy(void) {
    GpuPaths paths = {
        "tests/fixtures/sys_mod_loaded", "tests/fixtures/proc_busy", "/tmp/none", "h"};
    ASSERT_INT_EQ(gpuUnload(&paths, true), -1);
}

static void testUnloadDryRun(void) {
    GpuPaths paths = {
        "tests/fixtures/sys_mod_loaded", "tests/fixtures/proc_empty", "/tmp/none", "h"};
    ASSERT_INT_EQ(gpuUnload(&paths, true), 0);
}

static void testUnloadAlreadyUnloaded(void) {
    GpuPaths paths = {"tests/fixtures/sys_mod_empty", "tests/fixtures/proc_busy", "/tmp/none", "h"};
    ASSERT_INT_EQ(gpuUnload(&paths, true), 0);
}

static void testHelperArgv(void) {
    char* argv[3] = {0};
    ASSERT_INT_EQ(gpuBuildHelperArgv("/usr/local/bin/powerctl-helper", "gpu-off", argv, 3), 0);
    ASSERT_STR_EQ(argv[0], "/usr/local/bin/powerctl-helper");
    ASSERT_STR_EQ(argv[1], "gpu-off");
    ASSERT_TRUE(argv[2] == NULL);
    ASSERT_INT_EQ(gpuBuildHelperArgv("h", "gpu-on", argv, 2), -1);
}

static void testSessionContentEco(void) {
    char buf[256];
    ASSERT_INT_EQ(gpuSessionModeContent(true, buf, sizeof buf), 0);
    ASSERT_STR_EQ(buf,
                  "debug {\n"
                  "    ignore-drm-device \"/dev/dri/card1\"\n"
                  "    ignore-drm-device \"/dev/dri/renderD129\"\n"
                  "}\n");
}

static void testSessionContentNormal(void) {
    char buf[256];
    ASSERT_INT_EQ(gpuSessionModeContent(false, buf, sizeof buf), 0);
    ASSERT_STR_EQ(buf, "");
}

static void testSessionContentTooSmall(void) {
    char buf[16];
    ASSERT_INT_EQ(gpuSessionModeContent(true, buf, sizeof buf), -1);
}

static void testGpuRunRestoresEcoState(void) {
    char template[] = "/tmp/powerctl-run-XXXXXX";
    char* dir = mkdtemp(template);
    ASSERT_TRUE(dir != NULL);
    if (dir == NULL)
        return;
    char systemDir[160];
    char helperPath[160];
    char pinPath[160];
    size_t dirLen = strlen(dir);
    ASSERT_TRUE(dirLen + 20 < sizeof systemDir);
    snprintf(systemDir, sizeof systemDir, "%s/sys", dir);
    snprintf(helperPath, sizeof helperPath, "%s/helper", dir);
    snprintf(pinPath, sizeof pinPath, "%s/pin", dir);
    char moduleDir[200];
    snprintf(moduleDir, sizeof moduleDir, "%s/module", systemDir);
    mkdir(systemDir, 0700);
    mkdir(moduleDir, 0700);
    FILE* helper = fopen(helperPath, "w");
    ASSERT_TRUE(helper != NULL);
    if (helper != NULL) {
        fprintf(helper,
                "#!/bin/sh\n"
                "case \"$1\" in\n"
                "  gpu-on) mkdir -p \"$SYSDIR/module/nvidia_drm\" ;;\n"
                "  gpu-off) rm -rf \"$SYSDIR/module/nvidia_drm\" ;;\n"
                "esac\n");
        fclose(helper);
    }
    chmod(helperPath, 0755);
    setenv("SYSDIR", systemDir, 1);
    GpuPaths paths = {systemDir, "tests/fixtures/proc_empty", pinPath, helperPath};
    char* command[] = {"true", NULL};
    ASSERT_INT_EQ(gpuRun(&paths, 1, command), 0);
    ASSERT_INT_EQ(gpuStateOf(&paths), GPU_UNLOADED);
    ASSERT_FALSE(gpuPinned(&paths));
    unlink(helperPath);
    unlink(pinPath);
    rmdir(moduleDir);
    rmdir(systemDir);
    rmdir(dir);
    unsetenv("SYSDIR");
}

static void testSessionModeIsEco(void) {
    ASSERT_TRUE(gpuSessionModeIsEco("tests/fixtures/niri_eco.kdl"));
    ASSERT_FALSE(gpuSessionModeIsEco("tests/fixtures/niri_normal.kdl"));
    ASSERT_FALSE(gpuSessionModeIsEco("tests/fixtures/missing.kdl"));
}

int main(void) {
    testStateLoaded();
    testStateUnloaded();
    testStateUnknown();
    testBusyDescribe();
    testBusyEmpty();
    testPinLifecycle();
    testStalePinIsIgnored();
    testUnloadRefusedWhenPinned();
    testUnloadRefusedWhenBusy();
    testUnloadDryRun();
    testUnloadAlreadyUnloaded();
    testHelperArgv();
    testSessionContentEco();
    testSessionContentNormal();
    testSessionContentTooSmall();
    testGpuRunRestoresEcoState();
    testSessionModeIsEco();
    return testReport("test_gpu");
}
