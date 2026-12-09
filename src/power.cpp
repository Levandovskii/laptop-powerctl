#include "laptop-powerctl/power.hpp"

#include <array>
#include <format>
#include <print>
#include <string>
#include <unistd.h>
#include <vector>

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

PowerSource powerSourceOf(const std::filesystem::path& sysfsRoot) {    constexpr std::array<std::string_view, 4> AC_TYPES{"Mains", "USB", "USB_PD", "USB_C"};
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
        std::println("would set profile {}", profile);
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
        std::println("would set trickle charge {}", enable ? "on" : "off");
        return;
    }
    if (runCommandInherit(args, std::chrono::milliseconds{10000}) != 0)
        logWarn("failed to {} the trickle_charge action", enable ? "enable" : "disable");
}

namespace {

std::string_view hookCommandFor(const Config& config, PowerSource source) {
    switch (source) {
    case PowerSource::Ac:
        return config.hookOnAc;
    case PowerSource::Battery:
        return config.hookOnBattery;
    case PowerSource::Unknown:
        return {};
    }
    return {};
}

std::expected<void, Error>
applyHook(const Config& config, PowerSource source, bool dryRun, uid_t effectiveUid) {
    const std::string_view command = hookCommandFor(config, source);
    if (command.empty() || !hookRunsAsUser(effectiveUid))
        return {};
    if (dryRun) {
        std::println("would run hook: {}", command);
        return {};
    }
    const HookResult result = runHook(command, std::chrono::seconds{config.hookTimeout});
    if (result.timedOut) {
        logWarn("hook timed out after {} s: {}", config.hookTimeout, command);
        return std::unexpected(Error::Spawn);
    }
    if (result.status != 0) {
        logWarn("hook exited with status {}: {}", result.status, command);
        return std::unexpected(Error::Spawn);
    }
    printHookOutput(result.output);
    return {};
}

void printAppliedSummary(const Config& config, PowerSource source, uid_t effectiveUid) {
    if (quiet())
        return;
    const std::string_view gpuText = gpuActionName(gpuActionFor(config, source));
    std::string_view hookText{"none"};
    if (!hookCommandFor(config, source).empty())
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

    if (const auto pmResult = pmApply(config, sysfsRoot, source, dryRun); !pmResult)
        logWarn("pm step failed: {}", describe(pmResult.error()));

    const bool gpuFailed = applyGpuStep(config, sysfsRoot, dryRun, source);
    applyPpdTrickle(config, dryRun);

    const bool hookFailed = !applyHook(config, source, dryRun, effectiveUid);

    if (config.notify && !dryRun && !profileFailed && !gpuFailed && !hookFailed)
        notifyApplied(config, source);
    if (!dryRun && !profileFailed && !gpuFailed && !hookFailed)
        printAppliedSummary(config, source, effectiveUid);

    if (profileFailed || gpuFailed || hookFailed)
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
                     R"("battery_gpu":"{}","hook_on_ac":"{}","hook_on_battery":"{}",)"
                     R"("hook_timeout":{}}})",
                     sourceName(source),
                     jsonEscape(profile),
                     gpuActionName(gpuActionFor(config, source)),
                     jsonEscape(config.acGpu),
                     jsonEscape(config.batteryGpu),
                     jsonEscape(config.hookOnAc),
                     jsonEscape(config.hookOnBattery),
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
    std::println("hook_on_ac: {}", config.hookOnAc.empty() ? "none" : config.hookOnAc);
    std::println("hook_on_battery: {}",
                 config.hookOnBattery.empty() ? "none" : config.hookOnBattery);
    std::println("hook_timeout: {}", config.hookTimeout);
}

}
