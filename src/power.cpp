#include "laptop-powerctl/power.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <print>
#include <string>
#include <unistd.h>
#include <vector>

#include "laptop-powerctl/brightness.hpp"
#include "laptop-powerctl/charge.hpp"
#include "laptop-powerctl/color.hpp"
#include "laptop-powerctl/exec.hpp"
#include "laptop-powerctl/gpu.hpp"
#include "laptop-powerctl/hook.hpp"
#include "laptop-powerctl/json.hpp"
#include "laptop-powerctl/log.hpp"
#include "laptop-powerctl/notify.hpp"
#include "laptop-powerctl/paths.hpp"
#include "laptop-powerctl/pm.hpp"
#include "laptop-powerctl/sysfs.hpp"

namespace laptop_powerctl {

std::optional<std::filesystem::path> findPowerSupply(const std::filesystem::path& sysfsRoot,
                                                     std::string_view type) {
    const std::filesystem::path SUPPLY_DIR{"class/power_supply"};
    std::error_code error;
    std::filesystem::directory_iterator iterator{sysfsRoot / SUPPLY_DIR, error};
    if (!error) {
        for (const auto& entry : iterator) {
            const auto name = entry.path().filename();
            const auto candidate = (SUPPLY_DIR / name / "type").string();
            const auto value = readSysfs(sysfsRoot, candidate);
            if (value && *value == type)
                return SUPPLY_DIR / name;
        }
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> findAcSupply(const std::filesystem::path& sysfsRoot) {
    constexpr std::array<std::string_view, 4> AC_TYPES{"Mains", "USB", "USB_PD", "USB_C"};
    std::optional<std::filesystem::path> fallback;
    for (const auto type : AC_TYPES) {
        const auto supply = findPowerSupply(sysfsRoot, type);
        if (!supply)
            continue;
        const auto value = readSysfs(sysfsRoot, (*supply / "online").string());
        if (value && *value == "1")
            return supply;
        if (!fallback)
            fallback = supply;
    }
    return fallback;
}

PowerSource powerSourceOf(const std::filesystem::path& sysfsRoot) {
    constexpr std::array<std::string_view, 4> AC_TYPES{"Mains", "USB", "USB_PD", "USB_C"};
    bool offline{false};
    for (const auto type : AC_TYPES) {
        const auto supply = findPowerSupply(sysfsRoot, type);
        if (!supply)
            continue;
        const auto value = readSysfs(sysfsRoot, (*supply / "online").string());
        if (!value)
            continue;
        if (*value == "1")
            return PowerSource::Ac;
        offline = true;
    }
    return offline ? PowerSource::Battery : PowerSource::Unknown;
}

std::string_view sourceName(PowerSource source) {
    switch (source) {
    case PowerSource::Ac:
        return "ac";
    case PowerSource::Battery:
        return "battery";
    case PowerSource::Unknown:
        return "unknown";
    }
    return "unknown";
}

std::string_view profileFor(const Config& config, PowerSource source) {
    return source == PowerSource::Battery ? config.batteryProfile : config.acProfile;
}

std::expected<void, Error> applyProfile(const Config& config, PowerSource source, bool dryRun) {
    const std::string profile{profileFor(config, source)};
    if (dryRun) {
        printPlan("would set profile {}", profile);
        return {};
    }
    const auto helper = helperExecutable();
    std::error_code error;
    if (std::filesystem::is_regular_file(helper, error)) {
        const std::vector<std::string> viaHelper{helper.string(), "profile-set", profile};
        if (runCommandInherit(viaHelper, std::chrono::milliseconds{10000}) == 0) {
            logInfo("power profile set to {} via helper", profile);
            return {};
        }
    }
    const std::vector<std::string> direct{"powerprofilesctl", "set", profile};
    if (runCommand(direct, std::chrono::milliseconds{10000}) == 0) {
        logInfo("power profile set to {}", profile);
        return {};
    }
    logWarn("failed to set power profile {}; check that laptop-powerctl-helper has the setuid bit "
            "and that polkit authorizes profile changes, and make sure no other tool changes "
            "the CPU governor",
            profile);
    return std::unexpected(Error::Spawn);
}

GpuAction gpuActionFor(const Config& config, PowerSource source) {
    std::string_view value;
    switch (source) {
    case PowerSource::Ac:
        value = config.acGpu;
        break;
    case PowerSource::Battery:
        value = config.batteryGpu;
        break;
    case PowerSource::Unknown:
        return GpuAction::Keep;
    }
    if (value == "on")
        return GpuAction::On;
    if (value == "off")
        return GpuAction::Off;
    return GpuAction::Keep;
}

std::string_view gpuActionName(GpuAction action) {
    switch (action) {
    case GpuAction::On:
        return "on";
    case GpuAction::Off:
        return "off";
    case GpuAction::Keep:
        return "keep";
    }
    return "keep";
}

bool applyGpuStep(const Config& config,
                  const std::filesystem::path& sysfsRoot,
                  bool dryRun,
                  PowerSource source) {
    const GpuAction action = gpuActionFor(config, source);
    if (action == GpuAction::Keep)
        return false;
    GpuPaths paths = gpuPathsDefault();
    paths.sysfsRoot = sysfsRoot;
    const auto applied =
        action == GpuAction::On ? gpuLoad(paths, config, dryRun) : gpuUnload(paths, config, dryRun);
    if (applied)
        return false;
    logWarn("cannot power the dGPU {}: {}", gpuActionName(action), describe(applied.error()));
    return !dryRun;
}

std::string_view brightnessFor(const Config& config, PowerSource source) {
    switch (source) {
    case PowerSource::Ac:
        return config.acBrightness;
    case PowerSource::Battery:
        return config.batteryBrightness;
    case PowerSource::Unknown:
        return "keep";
    }
    return "keep";
}

bool applyBrightnessStep(const Config& config,
                         const std::filesystem::path& sysfsRoot,
                         PowerSource source,
                         bool dryRun) {
    const std::string_view value = brightnessFor(config, source);
    if (value == "keep")
        return false;
    int percent{};
    const auto [pointer, error] =
        std::from_chars(value.data(), value.data() + value.size(), percent);
    if (error != std::errc{} || pointer != value.data() + value.size())
        return false;
    const auto device = backlightFind(sysfsRoot, config.backlight);
    if (!device) {
        if (config.backlight.empty()) {
            logWarn("cannot find a backlight, skipping the brightness step: {}",
                    describe(device.error()));
            return false;
        }
        logWarn("cannot find the configured backlight: {}", describe(device.error()));
        return !dryRun;
    }
    const int target = std::clamp(percent, 1, 100);
    if (dryRun) {
        printPlan("would set brightness {}% on {}", target, device->name);
        return false;
    }
    const std::vector<std::string> args{
        helperExecutable().string(),
        "brightness-set",
        device->name,
        std::to_string(target),
    };
    if (runCommandInherit(args, std::chrono::milliseconds{10000}) != 0) {
        logWarn("failed to set brightness {}% on {}", target, device->name);
        return true;
    }
    return false;
}

void applyChargeLimitStep(const Config& config,
                          const std::filesystem::path& sysfsRoot,
                          bool dryRun) {
    if (config.chargeLimit == "keep")
        return;
    const auto device = chargeDevice(sysfsRoot);
    if (!device) {
        logWarn("cannot apply the charge limit: {}", describe(device.error()));
        return;
    }
    if (!device->limit) {
        logWarn("cannot apply the charge limit: {}", describe(Error::Unsupported));
        return;
    }
    int percent{};
    const auto [pointer, error] = std::from_chars(
        config.chargeLimit.data(), config.chargeLimit.data() + config.chargeLimit.size(), percent);
    if (error != std::errc{} || pointer != config.chargeLimit.data() + config.chargeLimit.size())
        return;
    if (dryRun) {
        printPlan("would set charge limit {}% on {}", percent, device->name);
        return;
    }
    const std::vector<std::string> args{
        helperExecutable().string(),
        "charge-set",
        device->name,
        std::to_string(percent),
    };
    if (runCommandInherit(args, std::chrono::milliseconds{10000}) != 0)
        logWarn("failed to set the charge limit");
}

void applyConservationStep(const Config& config,
                           const std::filesystem::path& sysfsRoot,
                           bool dryRun) {
    if (config.conservationMode == "auto")
        return;
    const auto device = conservationDevice(sysfsRoot);
    if (!device) {
        logWarn("cannot apply the conservation mode: {}", describe(device.error()));
        return;
    }
    const bool enable = config.conservationMode == "on";
    if (dryRun) {
        printPlan("would set conservation mode {}", enable ? "on" : "off");
        return;
    }
    const std::vector<std::string> args{
        helperExecutable().string(),
        "conservation-set",
        device->name,
        enable ? "on" : "off",
    };
    if (runCommandInherit(args, std::chrono::milliseconds{10000}) != 0)
        logWarn("failed to set the conservation mode");
}

void applyChargeStep(const Config& config, const std::filesystem::path& sysfsRoot, bool dryRun) {
    applyChargeLimitStep(config, sysfsRoot, dryRun);
    applyConservationStep(config, sysfsRoot, dryRun);
}

void notifyApplied(const Config& config, PowerSource source) {
    const std::string summary = source == PowerSource::Battery ? "Power: battery" : "Power: AC";
    const std::string body = std::format("profile={}", profileFor(config, source));
    if (const auto notified = notifySend(summary, body);
        !notified && notified.error() != Error::Unsupported)
        logInfo("notification was not shown: {}", describe(notified.error()));
}

void applyPpdTrickle(const Config& config, bool dryRun) {
    if (config.trickleCharge == "auto")
        return;
    const bool enable = config.trickleCharge == "on";
    const std::vector<std::string> args{
        helperExecutable().string(),
        "ppd-action",
        "trickle_charge",
        enable ? "on" : "off",
    };
    if (dryRun) {
        printPlan("would set trickle charge {}", enable ? "on" : "off");
        return;
    }
    if (runCommandInherit(args, std::chrono::milliseconds{10000}) != 0)
        logWarn("failed to {} the trickle_charge action", enable ? "enable" : "disable");
}

namespace {

void printAppliedSummary(const Config& config,
                         PowerSource source,
                         uid_t effectiveUid,
                         const HookReport& hooks) {
    if (quiet())
        return;
    const std::string_view gpuText = gpuActionName(gpuActionFor(config, source));
    std::string_view hookText{"none"};
    if (hooks.total != 0)
        hookText = hookRunsAsUser(effectiveUid) ? "ran" : "skipped (root)";
    std::println(stderr,
                 "applied: source={} profile={} gpu={} hook={}",
                 sourceName(source),
                 profileFor(config, source),
                 gpuText,
                 hookText);
}

}

std::expected<void, Error> applyPolicyWithUid(const Config& config,
                                              const std::filesystem::path& sysfsRoot,
                                              PowerSource source,
                                              bool dryRun,
                                              uid_t effectiveUid) {
    const bool profileFailed = !applyProfile(config, source, dryRun);
    const bool brightnessFailed = applyBrightnessStep(config, sysfsRoot, source, dryRun);

    if (const auto pmResult = pmApply(config, sysfsRoot, source, dryRun); !pmResult)
        logWarn("pm step failed: {}", describe(pmResult.error()));

    applyChargeStep(config, sysfsRoot, dryRun);

    const bool gpuFailed = applyGpuStep(config, sysfsRoot, dryRun, source);
    applyPpdTrickle(config, dryRun);

    const HookReport hooks = runHooks(config, sourceName(source), dryRun, effectiveUid);
    const bool hookFailed = hooks.failed;

    if (config.notify && !dryRun && !profileFailed && !brightnessFailed && !gpuFailed &&
        !hookFailed)
        notifyApplied(config, source);
    if (!dryRun && !profileFailed && !brightnessFailed && !gpuFailed && !hookFailed)
        printAppliedSummary(config, source, effectiveUid, hooks);

    if (profileFailed || brightnessFailed || gpuFailed || hookFailed)
        return std::unexpected(Error::Spawn);
    return {};
}

std::expected<void, Error> applyPolicy(const Config& config,
                                       const std::filesystem::path& sysfsRoot,
                                       PowerSource source,
                                       bool dryRun) {
    return applyPolicyWithUid(config, sysfsRoot, source, dryRun, geteuid());
}

void printPolicy(const Config& config, PowerSource source, bool json) {
    const std::string profile{profileFor(config, source)};
    if (json) {
        std::println(R"({{"source":"{}","profile":"{}","gpu":"{}","ac_gpu":"{}",)"
                     R"("battery_gpu":"{}","ac_brightness":"{}","battery_brightness":"{}",)"
                     R"("backlight":"{}","charge_limit":"{}","conservation_mode":"{}",)"
                     R"("hook_timeout":{}}})",
                     sourceName(source),
                     jsonEscape(profile),
                     gpuActionName(gpuActionFor(config, source)),
                     jsonEscape(config.acGpu),
                     jsonEscape(config.batteryGpu),
                     jsonEscape(config.acBrightness),
                     jsonEscape(config.batteryBrightness),
                     jsonEscape(config.backlight.empty() ? std::string_view{"auto"}
                                                         : std::string_view{config.backlight}),
                     jsonEscape(config.chargeLimit),
                     jsonEscape(config.conservationMode),
                     config.hookTimeout);
        return;
    }
    const bool onAc = source == PowerSource::Ac;
    std::println("source: {}", paintOut(sourceName(source), onAc ? COLOR_GREEN : COLOR_YELLOW));
    std::string_view profileColor = COLOR_DIM;
    if (profile == "performance") {
        profileColor = COLOR_CYAN;
    } else if (profile == "power-saver") {
        profileColor = COLOR_GREEN;
    }
    std::println("profile: {}", paintOut(profile, profileColor));
    const std::string_view gpuAction = gpuActionName(gpuActionFor(config, source));
    std::println("gpu: {}", paintOut(gpuAction, gpuAction == "keep" ? COLOR_DIM : COLOR_GREEN));
    std::println("ac_gpu: {}", config.acGpu);
    std::println("battery_gpu: {}", config.batteryGpu);
    std::println("ac_brightness: {}", config.acBrightness);
    std::println("battery_brightness: {}", config.batteryBrightness);
    std::println("backlight: {}", config.backlight.empty() ? "auto" : config.backlight);
    std::println("charge_limit: {}", config.chargeLimit);
    std::println("conservation_mode: {}", config.conservationMode);
    std::println("hook_timeout: {}", config.hookTimeout);
}

}
