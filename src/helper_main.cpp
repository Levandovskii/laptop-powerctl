#include "laptop-powerctl/brightness.hpp"
#include "laptop-powerctl/charge.hpp"
#include "laptop-powerctl/pm.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <print>
#include <span>
#include <string_view>
#include <unistd.h>

namespace {

int exitCodeFor(laptop_powerctl::Error error) {
    if (error == laptop_powerctl::Error::Busy)
        return 3;
    if (error == laptop_powerctl::Error::Invalid)
        return 2;
    if (error == laptop_powerctl::Error::Unsupported)
        return 4;
    return 1;
}

void printUsage(std::string_view program) {
    std::println(stderr,
                 "usage: {} gpu-off|gpu-on|gpu-off-clear|gpu-unload|gpu-load|gpu-pm <auto|on>|"
                 "pm-set <key> <value>|"
                 "profile-set <name>|ppd-action <name> <on|off>|usb-autosuspend <auto|on>|"
                 "usb-autosuspend-device <name>|usb-autosuspend-clear|cpu-power|"
                 "brightness-set <name> <percent>|charge-set <name> <percent>|"
                 "conservation-set <name> <on|off>",
                 program);
}

using Arguments = std::span<const std::string_view>;

int handleGpuOff(Arguments arguments, const laptop_powerctl::GpuPaths& paths) {
    (void)arguments;
    const auto result = laptop_powerctl::helperGpuOff(paths);
    return result ? 0 : exitCodeFor(result.error());
}

int handleGpuOn(Arguments arguments, const laptop_powerctl::GpuPaths& paths) {
    (void)arguments;
    const auto result = laptop_powerctl::helperGpuOn(paths);
    return result ? 0 : exitCodeFor(result.error());
}

int handleGpuOffClear(Arguments arguments, const laptop_powerctl::GpuPaths& paths) {
    (void)arguments;
    const auto result = laptop_powerctl::helperGpuOffClear(paths);
    return result ? 0 : exitCodeFor(result.error());
}

int handleGpuUnload(Arguments arguments, const laptop_powerctl::GpuPaths& paths) {
    (void)arguments;
    const auto result = laptop_powerctl::helperGpuUnload(paths);
    return result ? 0 : exitCodeFor(result.error());
}

int handleGpuLoad(Arguments arguments, const laptop_powerctl::GpuPaths& paths) {
    (void)arguments;
    const auto result = laptop_powerctl::helperGpuLoad(paths);
    return result ? 0 : exitCodeFor(result.error());
}

int handlePmSet(Arguments arguments, const laptop_powerctl::GpuPaths& paths) {
    const auto result = laptop_powerctl::helperPmSet(paths.sysfsRoot, arguments[0], arguments[1]);
    return result ? 0 : exitCodeFor(result.error());
}

int handleProfileSet(Arguments arguments, const laptop_powerctl::GpuPaths& paths) {
    (void)paths;
    const auto result = laptop_powerctl::helperProfileSet(arguments[0]);
    return result ? 0 : exitCodeFor(result.error());
}

int handlePpdAction(Arguments arguments, const laptop_powerctl::GpuPaths& paths) {
    (void)paths;
    const bool enable = arguments[1] == "on";
    if (!enable && arguments[1] != "off")
        return 2;
    const auto result = laptop_powerctl::helperPpdAction(arguments[0], enable);
    return result ? 0 : exitCodeFor(result.error());
}

int handleGpuRuntimePm(Arguments arguments, const laptop_powerctl::GpuPaths& paths) {
    if (arguments[0] != "auto" && arguments[0] != "on")
        return 2;
    const auto result = laptop_powerctl::helperGpuRuntimePm(paths, arguments[0] == "auto");
    return result ? 0 : exitCodeFor(result.error());
}

int validateUsbAutosuspend(Arguments arguments) {
    if (arguments[0] != "auto" && arguments[0] != "on")
        return 2;
    return 0;
}

int handleUsbAutosuspend(Arguments arguments, const laptop_powerctl::GpuPaths& paths) {
    if (validateUsbAutosuspend(arguments) != 0)
        return 2;
    const auto result = laptop_powerctl::helperUsbAutosuspend(paths, arguments[0] == "auto");
    return result ? 0 : exitCodeFor(result.error());
}

int handleUsbAutosuspendDevice(Arguments arguments, const laptop_powerctl::GpuPaths& paths) {
    const auto result = laptop_powerctl::helperUsbAutosuspendDevice(paths, arguments[0]);
    return result ? 0 : exitCodeFor(result.error());
}

int handleUsbAutosuspendClear(Arguments arguments, const laptop_powerctl::GpuPaths& paths) {
    (void)arguments;
    const auto result = laptop_powerctl::helperUsbAutosuspendClear(paths);
    return result ? 0 : exitCodeFor(result.error());
}

int handleBrightnessSet(Arguments arguments, const laptop_powerctl::GpuPaths& paths) {
    const auto result =
        laptop_powerctl::helperBrightnessSet(paths.sysfsRoot, arguments[0], arguments[1]);
    return result ? 0 : exitCodeFor(result.error());
}

int handleChargeSet(Arguments arguments, const laptop_powerctl::GpuPaths& paths) {
    const auto result =
        laptop_powerctl::helperChargeSet(paths.sysfsRoot, arguments[0], arguments[1]);
    return result ? 0 : exitCodeFor(result.error());
}

int handleConservationSet(Arguments arguments, const laptop_powerctl::GpuPaths& paths) {
    const auto result =
        laptop_powerctl::helperConservationSet(paths.sysfsRoot, arguments[0], arguments[1]);
    return result ? 0 : exitCodeFor(result.error());
}

int handleCpuPower(Arguments arguments, const laptop_powerctl::GpuPaths& paths) {
    (void)arguments;
    const auto result = laptop_powerctl::helperCpuPower(paths);
    if (!result)
        return exitCodeFor(result.error());
    std::println("{:.1f}", *result);
    return 0;
}

struct Operation {
    std::string_view name;
    std::size_t argumentCount;
    int (*run)(Arguments, const laptop_powerctl::GpuPaths&);
    bool mutating;
    int (*validate)(Arguments){nullptr};
};

constexpr Operation OP_GPU_OFF{
    .name = "gpu-off",
    .argumentCount = 0,
    .run = handleGpuOff,
    .mutating = true,
};
constexpr Operation OP_GPU_ON{
    .name = "gpu-on",
    .argumentCount = 0,
    .run = handleGpuOn,
    .mutating = true,
};
constexpr Operation OP_GPU_OFF_CLEAR{
    .name = "gpu-off-clear",
    .argumentCount = 0,
    .run = handleGpuOffClear,
    .mutating = true,
};
constexpr Operation OP_GPU_UNLOAD{
    .name = "gpu-unload",
    .argumentCount = 0,
    .run = handleGpuUnload,
    .mutating = true,
};
constexpr Operation OP_GPU_LOAD{
    .name = "gpu-load",
    .argumentCount = 0,
    .run = handleGpuLoad,
    .mutating = true,
};
constexpr Operation OP_PM_SET{
    .name = "pm-set",
    .argumentCount = 2,
    .run = handlePmSet,
    .mutating = true,
};
constexpr Operation OP_GPU_PM{
    .name = "gpu-pm",
    .argumentCount = 1,
    .run = handleGpuRuntimePm,
    .mutating = true,
};
constexpr Operation OP_PROFILE_SET{
    .name = "profile-set",
    .argumentCount = 1,
    .run = handleProfileSet,
    .mutating = true,
};
constexpr Operation OP_PPD_ACTION{
    .name = "ppd-action",
    .argumentCount = 2,
    .run = handlePpdAction,
    .mutating = true,
};
constexpr Operation OP_USB_AUTOSUSPEND{
    .name = "usb-autosuspend",
    .argumentCount = 1,
    .run = handleUsbAutosuspend,
    .mutating = true,
    .validate = validateUsbAutosuspend,
};
constexpr Operation OP_USB_AUTOSUSPEND_DEVICE{
    .name = "usb-autosuspend-device",
    .argumentCount = 1,
    .run = handleUsbAutosuspendDevice,
    .mutating = true,
};
constexpr Operation OP_USB_AUTOSUSPEND_CLEAR{
    .name = "usb-autosuspend-clear",
    .argumentCount = 0,
    .run = handleUsbAutosuspendClear,
    .mutating = true,
};
constexpr Operation OP_CPU_POWER{
    .name = "cpu-power",
    .argumentCount = 0,
    .run = handleCpuPower,
    .mutating = false,
};
constexpr Operation OP_BRIGHTNESS_SET{
    .name = "brightness-set",
    .argumentCount = 2,
    .run = handleBrightnessSet,
    .mutating = true,
};
constexpr Operation OP_CHARGE_SET{
    .name = "charge-set",
    .argumentCount = 2,
    .run = handleChargeSet,
    .mutating = true,
};
constexpr Operation OP_CONSERVATION_SET{
    .name = "conservation-set",
    .argumentCount = 2,
    .run = handleConservationSet,
    .mutating = true,
};
constexpr std::array OPERATIONS{
    OP_GPU_OFF,
    OP_GPU_ON,
    OP_GPU_OFF_CLEAR,
    OP_GPU_UNLOAD,
    OP_GPU_LOAD,
    OP_PM_SET,
    OP_GPU_PM,
    OP_PROFILE_SET,
    OP_PPD_ACTION,
    OP_USB_AUTOSUSPEND,
    OP_USB_AUTOSUSPEND_DEVICE,
    OP_USB_AUTOSUSPEND_CLEAR,
    OP_CPU_POWER,
    OP_BRIGHTNESS_SET,
    OP_CHARGE_SET,
    OP_CONSERVATION_SET,
};

}

int main(int argc, char** argv) {
    if (!laptop_powerctl::callerAllowed()) {
        std::println(stderr, "laptop-powerctl-helper: caller is not in group wheel or sudo");
        return 1;
    }
    laptop_powerctl::sanitizeEnvironment();

    if (argc < 2) {
        printUsage(argv[0]);
        return 2;
    }
    const std::string_view name{argv[1]};
    const auto provided = static_cast<std::size_t>(argc - 2);
    const laptop_powerctl::GpuPaths paths = laptop_powerctl::gpuPathsDefault();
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
        const Arguments operationArguments{storage.data(), provided};
        if (operation.validate != nullptr) {
            const int code = operation.validate(operationArguments);
            if (code != 0) {
                printUsage(argv[0]);
                return code;
            }
        }
        int lockDescriptor = -1;
        if (operation.mutating) {
            const auto lock = laptop_powerctl::helperLockAcquire(paths.runDir);
            if (!lock) {
                if (lock.error() == laptop_powerctl::Error::Busy) {
                    std::println(stderr,
                                 "laptop-powerctl-helper: another operation is in progress");
                    return 3;
                }
                std::println(stderr,
                             "laptop-powerctl-helper: cannot take the helper lock: {} "
                             "(the helper must be installed setuid root)",
                             laptop_powerctl::describe(lock.error()));
                return exitCodeFor(lock.error());
            }
            lockDescriptor = *lock;
        }
        const int status = operation.run(operationArguments, paths);
        if (lockDescriptor >= 0)
            ::close(lockDescriptor);
        return status;
    }
    printUsage(argv[0]);
    return 2;
}
