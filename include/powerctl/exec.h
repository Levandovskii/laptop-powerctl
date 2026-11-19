#ifndef POWERCTL_EXEC_H
#define POWERCTL_EXEC_H

#include <stdbool.h>
#include <stddef.h>

#define EXEC_TIMEOUT_MS 5000

int commandRun(char* const argv[], int timeoutMs);
int commandRunInherit(char* const argv[], int timeoutMs);
int commandCaptureLine(const char* shellCommand, char* buf, size_t bufSize);
bool commandExists(const char* name);

#endif
