#include "niri-powerctl/pm.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <print>
#include <span>
#include <string_view>
#include <unistd.h>

namespace {

int exitCodeFor(niri_powerctl::Error error) {
    if (error == niri_powerctl::Error::Busy)
        return 3;
    if (error == niri_powerctl::Error::Invalid)
        return 2;
    return 1;
}

void printUsage(std::string_view program) {
    std::println(
        stderr,
        "usage: {} gpu-off|gpu-on|gpu-pm <auto|on>|pm-set <key> <value>|profile-set <name>|"
        "ppd-action <name> <on|off>|usb-autosuspend <auto|on>",
        program);
}

using Arguments = std::span<const std::string_view>;

int handleGpuOff(Arguments arguments, const niri_powerctl::GpuPaths& paths) {
    (void)arguments;
    const auto result = niri_powerctl::helperGpuOff(paths);
    return result ? 0 : exitCodeFor(result.error());
}

int handleGpuOn(Arguments arguments, const niri_powerctl::GpuPaths& paths) {
    (void)arguments;
    const auto result = niri_powerctl::helperGpuOn(paths);
    return result ? 0 : exitCodeFor(result.error());
}

int handlePmSet(Arguments arguments, const niri_powerctl::GpuPaths& paths) {
    const auto result = niri_powerctl::helperPmSet(paths.sysfsRoot, arguments[0], arguments[1]);
    return result ? 0 : exitCodeFor(result.error());
}

int handleProfileSet(Arguments arguments, const niri_powerctl::GpuPaths& paths) {
    (void)paths;
    const auto result = niri_powerctl::helperProfileSet(arguments[0]);
    return result ? 0 : exitCodeFor(result.error());
}

int handlePpdAction(Arguments arguments, const niri_powerctl::GpuPaths& paths) {
    (void)paths;
    const bool enable = arguments[1] == "on";
    if (!enable && arguments[1] != "off")
        return 2;
    const auto result = niri_powerctl::helperPpdAction(arguments[0], enable);
    return result ? 0 : exitCodeFor(result.error());
}

int handleGpuRuntimePm(Arguments arguments, const niri_powerctl::GpuPaths& paths) {
    if (arguments[0] != "auto" && arguments[0] != "on")
        return 2;
    const auto result = niri_powerctl::helperGpuRuntimePm(paths, arguments[0] == "auto");
    return result ? 0 : exitCodeFor(result.error());
}

int handleUsbAutosuspend(Arguments arguments, const niri_powerctl::GpuPaths& paths) {
    const auto result =
        niri_powerctl::helperUsbAutosuspend(paths.sysfsRoot, arguments[0] == "auto");
    return result ? 0 : exitCodeFor(result.error());
}

struct Operation {
    std::string_view name;
    std::size_t argumentCount;
    int (*run)(Arguments, const niri_powerctl::GpuPaths&);
};

constexpr Operation OP_GPU_OFF{
    .name = "gpu-off",
    .argumentCount = 0,
    .run = handleGpuOff,
};
constexpr Operation OP_GPU_ON{
    .name = "gpu-on",
    .argumentCount = 0,
    .run = handleGpuOn,
};
constexpr Operation OP_PM_SET{
    .name = "pm-set",
    .argumentCount = 2,
    .run = handlePmSet,
};
constexpr Operation OP_GPU_PM{
    .name = "gpu-pm",
    .argumentCount = 1,
    .run = handleGpuRuntimePm,
};
constexpr Operation OP_PROFILE_SET{
    .name = "profile-set",
    .argumentCount = 1,
    .run = handleProfileSet,
};
constexpr Operation OP_PPD_ACTION{
    .name = "ppd-action",
    .argumentCount = 2,
    .run = handlePpdAction,
};
constexpr Operation OP_USB_AUTOSUSPEND{
    .name = "usb-autosuspend",
    .argumentCount = 1,
    .run = handleUsbAutosuspend,
};
constexpr std::array OPERATIONS{
    OP_GPU_OFF,
    OP_GPU_ON,
    OP_PM_SET,
    OP_GPU_PM,
    OP_PROFILE_SET,
    OP_PPD_ACTION,
    OP_USB_AUTOSUSPEND,
};

}

int main(int argc, char** argv) {
    if (!niri_powerctl::callerAllowed()) {
        std::println(stderr, "niri-powerctl-helper: caller is not in group wheel or sudo");
        return 1;
    }
    unsetenv("LD_PRELOAD");
    unsetenv("LD_LIBRARY_PATH");
    unsetenv("LD_AUDIT");
    unsetenv("MODPROBE_OPTIONS");
    setenv("PATH", "/usr/sbin:/sbin:/usr/bin:/bin", 1);

    if (argc < 2) {
        printUsage(argv[0]);
        return 2;
    }
    const std::string_view name{argv[1]};
    const auto provided = static_cast<std::size_t>(argc - 2);
    const niri_powerctl::GpuPaths paths = niri_powerctl::gpuPathsDefault();
    for (const auto& operation : OPERATIONS) {
        if (operation.name != name)
            continue;
        if (operation.argumentCount != provided) {
            printUsage(argv[0]);
            return 2;
        }
        std::array<std::string_view, 2> storage{};
        for (std::size_t index = 0; index < provided; ++index)
            storage[index] = argv[index + 2];
        return operation.run(std::span<const std::string_view>{storage.data(), provided}, paths);
    }
    printUsage(argv[0]);
    return 2;
}
