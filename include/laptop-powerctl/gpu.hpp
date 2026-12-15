#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "laptop-powerctl/config.hpp"
#include "laptop-powerctl/error.hpp"
#include "laptop-powerctl/paths.hpp"

namespace laptop_powerctl {

enum class GpuState : std::uint8_t { Loaded, Partial, Unloaded, Unknown };
enum class GpuVendor : std::uint8_t { None, Nvidia, Amd };
enum class GpuOffMethod : std::uint8_t { RuntimePm, Acpi, None };
enum class GpuPowerState : std::uint8_t { D0, D1, D2, D3hot, D3cold, Unknown };

struct GpuDevice {
    GpuVendor vendor{GpuVendor::None};
    GpuPowerState power{GpuPowerState::Unknown};
    std::filesystem::path pciPath;
    std::vector<std::filesystem::path> functions;
    std::string cardNode;
    std::string renderNode;
    std::string runtimeStatus;
    std::string acpiPath;
    bool runtimeD3{false};
};

struct GpuOffRecord {
    std::string acpiPath;
    GpuVendor vendor{GpuVendor::None};
    std::string pciName;
    std::string bridgeName;
    std::vector<std::string> functionNames;
};

struct GpuPaths {
    std::filesystem::path sysfsRoot{"/sys"};
    std::filesystem::path procRoot{"/proc"};
    std::filesystem::path devRoot{"/dev"};
    std::filesystem::path runDir{"/run/laptop-powerctl"};
    std::filesystem::path pinPath;
    std::filesystem::path helperPath{helperExecutable()};
    std::filesystem::path modprobePath{"modprobe"};
    std::filesystem::path nvidiaSmiPath{"nvidia-smi"};
};

struct GpuDraw {
    bool moduleLoaded{false};
    std::optional<double> watts;
};

struct GpuReadiness {
    GpuOffMethod method{GpuOffMethod::None};
    bool safeToOff{false};
    std::string reason;
};

struct ModuleStatus {
    std::string state;
    long refCount{0};
};

struct StuckModule {
    std::string name;
    std::string state;
};

GpuPaths gpuPathsDefault();
std::optional<ModuleStatus> moduleStatus(const std::filesystem::path& procRoot,
                                         std::string_view name);
bool moduleStuck(const ModuleStatus& status);
std::optional<StuckModule> gpuStuckModule(const GpuPaths& paths);

std::expected<GpuDevice, Error> gpuDetect(const GpuPaths& paths);
std::expected<void, Error> gpuOffRecordSave(const GpuPaths& paths, const GpuDevice& device);
std::optional<GpuOffRecord> gpuOffRecordLoad(const GpuPaths& paths);
bool gpuOffRecordExists(const GpuPaths& paths);
std::expected<void, Error> gpuOffRecordClear(const GpuPaths& paths);
std::expected<void, Error> gpuOffRecordClearViaHelper(const GpuPaths& paths);
std::string_view gpuVendorName(GpuVendor vendor);
std::string_view gpuMethodName(GpuOffMethod method);
std::string_view gpuPowerStateName(GpuPowerState state);
std::vector<std::string> gpuDrmNodes(const GpuDevice& device);
GpuState gpuStateOf(const GpuPaths& paths);
std::string_view gpuStateName(GpuState state);
GpuDraw gpuDrawOf(const GpuPaths& paths);
std::string gpuPowerText(const GpuDraw& draw, GpuPowerState state);
std::expected<std::vector<pid_t>, Error> gpuBusyPids(const GpuPaths& paths);
std::string pidListText(const std::vector<pid_t>& pids);
std::expected<GpuOffMethod, Error> gpuResolveMethod(const GpuPaths& paths, const Config& config);
GpuReadiness gpuReadiness(const GpuPaths& paths,
                          const Config& config,
                          const GpuDevice& device,
                          std::span<const pid_t> busy);
bool gpuPinned(const GpuPaths& paths);
std::expected<void, Error> gpuPinWrite(const GpuPaths& paths, bool pinned);
std::expected<void, Error> gpuUnload(const GpuPaths& paths, const Config& config, bool dryRun);
std::expected<void, Error> gpuLoad(const GpuPaths& paths, const Config& config, bool dryRun);
std::expected<void, Error> gpuUnloadModules(const GpuPaths& paths, bool dryRun);
std::expected<void, Error> gpuLoadModules(const GpuPaths& paths, bool dryRun);
std::expected<int, Error>
gpuRun(const GpuPaths& paths, const Config& config, std::span<const std::string> command);
std::vector<std::string> unloadOrder();
std::vector<std::string> loadOrder();

}
