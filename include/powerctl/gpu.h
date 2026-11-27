#ifndef POWERCTL_GPU_H
#define POWERCTL_GPU_H

#include <stdbool.h>
#include <stddef.h>

typedef enum { GPU_LOADED, GPU_UNLOADED, GPU_UNKNOWN } GpuState;

typedef struct {
    const char* sysfsRoot;
    const char* procRoot;
    const char* pinPath;
    const char* helperPath;
} GpuPaths;

void gpuPathsDefault(GpuPaths* out);
GpuState gpuStateOf(const GpuPaths* paths);
int gpuBusyCount(const GpuPaths* paths);
int gpuBusyDescribe(const GpuPaths* paths, char* buf, size_t bufSize);
int gpuPinWrite(const GpuPaths* paths, bool pinned);
bool gpuPinned(const GpuPaths* paths);
int gpuBuildHelperArgv(const char* helperPath, const char* operation, char** argv, size_t argvSize);
int gpuUnload(const GpuPaths* paths, bool dryRun);
int gpuLoad(const GpuPaths* paths, bool dryRun);
int gpuSessionModeContent(bool eco, char* buf, size_t bufSize);
int gpuSessionModeWrite(const char* path, bool eco);
bool gpuSessionModeIsEco(const char* path);
int gpuRun(const GpuPaths* paths, int argc, char* argv[]);

#endif
