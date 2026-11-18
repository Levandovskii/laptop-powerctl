#include "powerctl/sysfs.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static int buildPath(const char* root, const char* relPath, char* buf, size_t bufSize) {
    size_t rootLen = strlen(root);
    size_t relLen = strlen(relPath);
    if (rootLen + 1 + relLen + 1 > bufSize)
        return -1;
    memcpy(buf, root, rootLen);
    buf[rootLen] = '/';
    memcpy(buf + rootLen + 1, relPath, relLen);
    buf[rootLen + 1 + relLen] = '\0';
    return 0;
}

int sysfsReadString(const char* root, const char* relPath, char* buf, size_t bufSize) {
    char path[SYSFS_PATH_LEN];
    if (bufSize == 0 || buildPath(root, relPath, path, sizeof path) != 0)
        return -1;
    FILE* file = fopen(path, "r");
    if (file == NULL)
        return -1;
    char* result = fgets(buf, (int)bufSize, file);
    int truncated = result != NULL && !feof(file) && strchr(result, '\n') == NULL;
    fclose(file);
    if (result == NULL || truncated)
        return -1;
    size_t len = strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' || buf[len - 1] == ' '))
        buf[--len] = '\0';
    return 0;
}

int sysfsWriteString(const char* root, const char* relPath, const char* value) {
    char path[SYSFS_PATH_LEN];
    if (buildPath(root, relPath, path, sizeof path) != 0)
        return -1;
    FILE* file = fopen(path, "w");
    if (file == NULL)
        return -1;
    size_t valueLen = strlen(value);
    size_t written = fwrite(value, 1, valueLen, file);
    int flushResult = fflush(file);
    int closeResult = fclose(file);
    if (written != valueLen || flushResult != 0 || closeResult != 0)
        return -1;
    return 0;
}

bool sysfsExists(const char* root, const char* relPath) {
    char path[SYSFS_PATH_LEN];
    if (buildPath(root, relPath, path, sizeof path) != 0)
        return false;
    struct stat info;
    return stat(path, &info) == 0;
}
