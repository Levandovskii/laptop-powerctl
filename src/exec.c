#include "powerctl/exec.h"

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

#define POLL_SLICE_MS 50
#define TERM_GRACE_MS 500

static void sleepMs(int ms) {
    struct timespec duration;
    duration.tv_sec = ms / 1000;
    duration.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&duration, NULL);
}

int commandRun(char* const argv[], int timeoutMs) {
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
    int elapsed = 0;
    while (elapsed < timeoutMs) {
        int status = 0;
        pid_t result = waitpid(pid, &status, WNOHANG);
        if (result == pid) {
            if (WIFEXITED(status) && WEXITSTATUS(status) == 0)
                return 0;
            return -1;
        }
        sleepMs(POLL_SLICE_MS);
        elapsed += POLL_SLICE_MS;
    }
    kill(pid, SIGTERM);
    int grace = 0;
    while (grace < TERM_GRACE_MS) {
        if (waitpid(pid, NULL, WNOHANG) == pid)
            return -1;
        sleepMs(POLL_SLICE_MS);
        grace += POLL_SLICE_MS;
    }
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    return -1;
}

int commandRunInherit(char* const argv[], int timeoutMs) {
    pid_t pid = 0;
    if (posix_spawnp(&pid, argv[0], NULL, NULL, argv, environ) != 0)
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
    int grace = 0;
    while (grace < TERM_GRACE_MS) {
        if (waitpid(pid, NULL, WNOHANG) == pid)
            return -1;
        sleepMs(POLL_SLICE_MS);
        grace += POLL_SLICE_MS;
    }
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    return -1;
}

int commandCaptureLine(const char* shellCommand, char* buf, size_t bufSize) {
    FILE* pipe = popen(shellCommand, "r");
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

bool commandExists(const char* name) {
    const char* path = getenv("PATH");
    if (path == NULL)
        return false;
    size_t nameLen = strlen(name);
    const char* cursor = path;
    while (*cursor != '\0') {
        const char* separator = strchr(cursor, ':');
        size_t dirLen = separator == NULL ? strlen(cursor) : (size_t)(separator - cursor);
        char candidate[512];
        if (dirLen + 1 + nameLen + 1 <= sizeof candidate) {
            memcpy(candidate, cursor, dirLen);
            candidate[dirLen] = '/';
            memcpy(candidate + dirLen + 1, name, nameLen);
            candidate[dirLen + 1 + nameLen] = '\0';
            if (access(candidate, X_OK) == 0)
                return true;
        }
        if (separator == NULL)
            break;
        cursor = separator + 1;
    }
    return false;
}
