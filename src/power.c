#include "powerctl/power.h"

#include "powerctl/log.h"
#include "powerctl/sysfs.h"

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char** environ;

#define COMMAND_TIMEOUT_MS 5000
#define POLL_SLICE_MS 50
#define DRIFT_RETRY_TICKS 15

PowerSource powerSourceOf(const char* sysfsRoot) {
    char value[8];
    if (sysfsReadString(sysfsRoot, "class/power_supply/ADP0/online", value, sizeof value) != 0)
        return POWER_UNKNOWN;
    return strcmp(value, "1") == 0 ? POWER_AC : POWER_BATTERY;
}

const char* powerProfileFor(const Config* cfg, PowerSource src) {
    return src == POWER_BATTERY ? cfg->batteryProfile : cfg->acProfile;
}

static void sleepMs(int ms) {
    struct timespec duration;
    duration.tv_sec = ms / 1000;
    duration.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&duration, NULL);
}

static int runCommand(char* const argv[], int timeoutMs) {
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    pid_t pid = 0;
    int spawnResult = posix_spawnp(&pid, argv[0], &actions, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&actions);
    if (spawnResult != 0)
        return -1;
    int waited = 0;
    while (waited < timeoutMs) {
        int status = 0;
        pid_t result = waitpid(pid, &status, WNOHANG);
        if (result == pid) {
            if (WIFEXITED(status) && WEXITSTATUS(status) == 0)
                return 0;
            return -1;
        }
        sleepMs(POLL_SLICE_MS);
        waited += POLL_SLICE_MS;
    }
    kill(pid, SIGTERM);
    waitpid(pid, NULL, 0);
    return -1;
}

int powerCurrentProfile(char* buf, size_t bufSize) {
    FILE* pipe = popen("powerprofilesctl get 2>/dev/null", "r");
    if (pipe == NULL)
        return -1;
    char* result = fgets(buf, (int)bufSize, pipe);
    pclose(pipe);
    if (result == NULL)
        return -1;
    size_t len = strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' || buf[len - 1] == ' '))
        buf[--len] = '\0';
    return 0;
}

int powerApplyProfile(const Config* cfg, PowerSource src, bool dryRun) {
    const char* profile = powerProfileFor(cfg, src);
    if (dryRun) {
        printf("would set profile=%s\n", profile);
        return 0;
    }
    char* argv[] = {"powerprofilesctl", "set", (char*)profile, NULL};
    if (runCommand(argv, COMMAND_TIMEOUT_MS) != 0) {
        logWarn("failed to set power profile: %s", profile);
        return 0;
    }
    logInfo("power profile set to %s", profile);
    return 0;
}

int powerWatchRun(const Config* cfg, const PowerWatchIo* io, int maxTicks) {
    PowerSource previous = POWER_UNKNOWN;
    char current[CONFIG_PROFILE_LEN];
    int failures = 0;
    for (int tick = 0; maxTicks < 0 || tick < maxTicks; tick++) {
        if (io->stopFlag != NULL && *io->stopFlag != 0)
            break;
        PowerSource source = io->readSource(io->ctx);
        if (source == POWER_UNKNOWN) {
            io->sleepMs(io->ctx, cfg->pollIntervalMs);
            continue;
        }
        const char* desired = powerProfileFor(cfg, source);
        bool transition = source != previous;
        bool drift = false;
        if (!transition && io->readProfile != NULL) {
            if (io->readProfile(io->ctx, current, sizeof current) == 0)
                drift = strcmp(current, desired) != 0;
        }
        bool attempt = transition || drift;
        if (attempt && !transition && failures > 0 && (tick % DRIFT_RETRY_TICKS) != 0)
            attempt = false;
        if (attempt) {
            if (io->apply(io->ctx, cfg, source) != 0)
                failures++;
            else
                failures = 0;
        }
        previous = source;
        io->sleepMs(io->ctx, cfg->pollIntervalMs);
    }
    return 0;
}

static PowerSource realReadSource(void* ctx) {
    return powerSourceOf((const char*)ctx);
}

static int realReadProfile(void* ctx, char* buf, size_t bufSize) {
    (void)ctx;
    return powerCurrentProfile(buf, bufSize);
}

static int realApply(void* ctx, const Config* cfg, PowerSource source) {
    (void)ctx;
    return powerApplyProfile(cfg, source, false);
}

static void realSleep(void* ctx, int ms) {
    (void)ctx;
    sleepMs(ms);
}

int powerWatch(const Config* cfg, const char* sysfsRoot, volatile sig_atomic_t* stopFlag) {
    PowerWatchIo io = {
        .readSource = realReadSource,
        .readProfile = realReadProfile,
        .apply = realApply,
        .sleepMs = realSleep,
        .stopFlag = stopFlag,
        .ctx = (void*)sysfsRoot,
    };
    return powerWatchRun(cfg, &io, -1);
}
