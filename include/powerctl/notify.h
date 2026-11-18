#ifndef POWERCTL_NOTIFY_H
#define POWERCTL_NOTIFY_H

#include <stddef.h>

#define NOTIFY_ARGV_LEN 6

int notifyBuildArgv(const char* summary, const char* body, char** argv, size_t argvSize);
int notifySend(const char* summary, const char* body);

#endif
