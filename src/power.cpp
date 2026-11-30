#include "niri-powerctl/power.hpp"

#include <format>
#include <print>
#include <string>
#include <vector>

#include "niri-powerctl/color.hpp"
#include "niri-powerctl/display.hpp"
#include "niri-powerctl/exec.hpp"
#include "niri-powerctl/gpu.hpp"
#include "niri-powerctl/json.hpp"
#include "niri-powerctl/log.hpp"
#include "niri-powerctl/niri.hpp"
#include "niri-powerctl/notify.hpp"
#include "niri-powerctl/paths.hpp"
#include "niri-powerctl/pm.hpp"
#include "niri-powerctl/session.hpp"
#include "niri-powerctl/sysfs.hpp"

namespace niri_powerctl {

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
    std::string_view fallback;
    if (type == "Mains")
        fallback = "ADP0";
    else if (type == "Battery")
        fallback = "BAT0";
    else
        return std::nullopt;
    auto path = SUPPLY_DIR / fallback;
    if (!sysfsExists(sysfsRoot, path.string()))
        return std::nullopt;
    return path;
}

PowerSource powerSourceOf(const std::filesystem::path& sysfsRoot) {
    const auto supply = findPowerSupply(sysfsRoot, "Mains");
    if (!supply)
        return PowerSource::Unknown;
    const auto value = readSysfs(sysfsRoot, (*supply / "online").string());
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

std::string modeForSource(const Config& config, PowerSource source) {
    if (const auto resolved = resolveDisplay(config))
        return source == PowerSource::Battery ? resolved->batteryMode : resolved->acMode;
    const std::string& configured =
        source == PowerSource::Battery ? config.batteryMode : config.acMode;
    return configured.empty() ? "auto" : configured;
}

std::expected<void, Error> applyProfile(const Config& config, PowerSource source, bool dryRun) {
    const std::string profile{profileFor(config, source)};
    if (dryRun) {
        std::println("would set profile={}", profile);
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
    logWarn("failed to set power profile {}; check that niri-powerctl-helper has the setuid bit "
            "and that polkit authorizes profile changes, and make sure no other tool "
            "(laptop-mode-tools, TLP) changes the CPU governor",
            profile);
    return std::unexpected(Error::Spawn);
}

bool powerShouldUnloadGpu(const Config& config, bool sessionIsEco) {
    return config.gpuEco && sessionIsEco;
}

bool applyGpuStep(const Config& config,
                  const std::filesystem::path& sysfsRoot,
                  bool dryRun,
                  bool sessionEco) {
    GpuPaths paths = gpuPathsDefault();
    paths.sysfsRoot = sysfsRoot;
    if (!sessionEco) {
        if (gpuStateOf(paths) != GpuState::Partial)
            return false;
        const auto loaded = gpuLoad(paths, dryRun);
        if (loaded)
            return false;
        logWarn("cannot finish loading the dGPU: {}", describe(loaded.error()));
        return !dryRun;
    }
    if (!powerShouldUnloadGpu(config, sessionEco))
        return false;
    const auto unloaded = gpuUnload(paths, dryRun);
    if (unloaded)
        return false;
    if (unloaded.error() == Error::Busy) {
        logInfo("dGPU stays loaded: {}", describe(unloaded.error()));
        return false;
    }
    logWarn("cannot unload the dGPU: {}", describe(unloaded.error()));
    return !dryRun;
}

void notifyApplied(const Config& config, PowerSource source) {
    const std::string summary = source == PowerSource::Battery ? "Power: battery" : "Power: AC";
    const std::string body = std::format(
        "profile={} mode={}", profileFor(config, source), modeForSource(config, source));
    if (const auto notified = notifySend(summary, body); !notified)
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
        std::string line;
        for (const auto& argument : args) {
            if (!line.empty())
                line += ' ';
            line += argument;
        }
        std::println("would run: {}", line);
        return;
    }
    if (runCommandInherit(args, std::chrono::milliseconds{10000}) != 0)
        logWarn("failed to {} the trickle_charge action", enable ? "enable" : "disable");
}

void printAppliedSummary(const Config& config, PowerSource source, bool sessionEco) {
    std::string_view gpuText = sessionEco ? "eco" : "session-normal";
    std::println(stderr,
                 "applied: source={} profile={} mode={} gpu={}",
                 sourceName(source),
                 profileFor(config, source),
                 modeForSource(config, source),
                 gpuText);
}

std::expected<void, Error> applyPolicy(const Config& config,
                                       const std::filesystem::path& sysfsRoot,
                                       PowerSource source,
                                       bool dryRun) {
    const bool profileFailed = !applyProfile(config, source, dryRun);

    if (const auto display = applyDisplay(config, source, dryRun);
        !display && display.error() != Error::Unsupported)
        logWarn("display step failed: {}", describe(display.error()));

    if (const auto pmResult = pmApply(config, sysfsRoot, source, dryRun); !pmResult)
        logWarn("pm step failed: {}", describe(pmResult.error()));

    const bool sessionEco = sessionIsEco(sessionIncludePath());
    const bool gpuFailed = applyGpuStep(config, sysfsRoot, dryRun, sessionEco);
    applyPpdTrickle(config, dryRun);

    if (config.notify && !dryRun && !profileFailed && !gpuFailed)
        notifyApplied(config, source);
    if (!dryRun && !profileFailed && !gpuFailed)
        printAppliedSummary(config, source, sessionEco);

    if (profileFailed || gpuFailed)
        return std::unexpected(Error::Spawn);
    return {};
}

void printPolicy(const Config& config, PowerSource source, bool json) {
    const std::string profile{profileFor(config, source)};
    const bool battery = source == PowerSource::Battery;
    const auto resolved = resolveDisplay(config);
    std::string mode;
    if (resolved)
        mode = battery ? resolved->batteryMode : resolved->acMode;
    const bool vrr = battery ? config.batteryVrr : config.acVrr;
    if (json) {
        std::println(R"({{"source":"{}","profile":"{}","mode":"{}","vrr":{},"gpu_eco":{}}})",
                     sourceName(source),
                     jsonEscape(profile),
                     jsonEscape(mode),
                     vrr,
                     config.gpuEco);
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
    std::println("mode: {}", mode);
    std::println("vrr: {}", paintOut(vrr ? "on" : "off", vrr ? COLOR_GREEN : COLOR_DIM));
    std::println("gpu_eco: {}",
                 paintOut(config.gpuEco ? "on" : "off", config.gpuEco ? COLOR_GREEN : COLOR_DIM));
}

}
