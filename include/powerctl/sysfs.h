#ifndef POWERCTL_SYSFS_H
#define POWERCTL_SYSFS_H

#include <stdbool.h>
#include <stddef.h>

#define SYSFS_PATH_LEN 512

int sysfsReadString(const char* root, const char* relPath, char* buf, size_t bufSize);
int sysfsWriteString(const char* root, const char* relPath, const char* value);
bool sysfsExists(const char* root, const char* relPath);

#endif
