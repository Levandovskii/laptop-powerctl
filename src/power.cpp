#include "powerctl/power.hpp"

#include <format>
#include <print>
#include <string>
#include <vector>

#include "powerctl/display.hpp"
#include "powerctl/exec.hpp"
#include "powerctl/json.hpp"
#include "powerctl/log.hpp"
#include "powerctl/notify.hpp"
#include "powerctl/pm.hpp"
#include "powerctl/gpu.hpp"
#include "powerctl/session.hpp"
#include "powerctl/sysfs.hpp"

namespace powerctl {

PowerSource powerSourceOf(const std::filesystem::path& sysfsRoot) {
    const auto value = readSysfs(sysfsRoot, "class/power_supply/ADP0/online");
    if (!value)
        return PowerSource::Unknown;
    return *value == "1" ? PowerSource::Ac : PowerSource::Battery;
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
        std::println("would set profile={}", profile);
        return {};
    }
    const std::vector<std::string> arguments{"powerprofilesctl", "set", profile};
    if (runCommand(arguments, DEFAULT_TIMEOUT) != 0) {
        logWarn("failed to set power profile {}; check polkit with `pkcheck --action-id "
                "org.freedesktop.UPower.PowerProfiles.switch-profile --process $$`",
                profile);
        return std::unexpected(Error::Spawn);
    }
    logInfo("power profile set to {}", profile);
    return {};
}

bool powerShouldUnloadGpu(const Config& config, PowerSource source, bool sessionIsEco) {
    return source == PowerSource::Battery && config.gpuEco && sessionIsEco;
}

std::expected<void, Error> applyPolicy(const Config& config,
                                       const std::filesystem::path& sysfsRoot,
                                       PowerSource source, bool dryRun) {
    (void)sysfsRoot;
    const auto profile = applyProfile(config, source, dryRun);
    if (!profile)
        return profile;

    const auto display = applyDisplay(config, source, dryRun);
    if (!display && display.error() != Error::Unsupported)
        logWarn("display step failed: {}", describe(display.error()));

    if (const auto pm = pmApply(config, sysfsRoot, source, dryRun); !pm)
        logWarn("pm step failed: {}", describe(pm.error()));

    if (powerShouldUnloadGpu(config, source, sessionIsEco(sessionIncludePath()))) {
        GpuPaths paths = gpuPathsDefault();
        paths.sysfsRoot = sysfsRoot;
        if (const auto unloaded = gpuUnload(paths, dryRun); !unloaded) {
            if (unloaded.error() == Error::Busy)
                logInfo("dGPU stays loaded: {}", describe(unloaded.error()));
            else
                logWarn("cannot unload the dGPU: {}", describe(unloaded.error()));
        }
    }

    if (config.notify && !dryRun) {
        const std::string summary =
            source == PowerSource::Battery ? "Power: battery" : "Power: AC";
        const std::string& mode =
            source == PowerSource::Battery ? config.batteryMode : config.acMode;
        const std::string body =
            std::format("profile={} mode={}", profileFor(config, source), mode);
        if (const auto notified = notifySend(summary, body); !notified)
            logInfo("notification was not shown: {}", describe(notified.error()));
    }
    return {};
}

void printPolicy(const Config& config, PowerSource source, bool json) {
    const std::string profile{profileFor(config, source)};
    const bool battery = source == PowerSource::Battery;
    const std::string& mode = battery ? config.batteryMode : config.acMode;
    const bool vrr = battery ? config.batteryVrr : config.acVrr;
    if (json) {
        std::println(
            "{{\"source\":\"{}\",\"profile\":\"{}\",\"mode\":\"{}\",\"vrr\":{},\"gpu_eco\":{}}}",
            sourceName(source), jsonEscape(profile), jsonEscape(mode), vrr, config.gpuEco);
        return;
    }
    std::println("source: {}", sourceName(source));
    std::println("profile: {}", profile);
    std::println("mode: {}", mode);
    std::println("vrr: {}", vrr ? "on" : "off");
    std::println("gpu_eco: {}", config.gpuEco ? "on" : "off");
}

}
