#ifndef POWERCTL_STATUS_H
#define POWERCTL_STATUS_H

#include "powerctl/config.h"

int statusPrint(const char* sysfsRoot, const Config* cfg);

#endif
