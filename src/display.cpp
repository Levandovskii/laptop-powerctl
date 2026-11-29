#include "niri-powerctl/display.hpp"

#include <charconv>
#include <cstdlib>
#include <format>
#include <print>
#include <string>

#include "niri-powerctl/exec.hpp"
#include "niri-powerctl/log.hpp"
#include "niri-powerctl/niri.hpp"

namespace niri_powerctl {
namespace {

constexpr double REFRESH_TOLERANCE{0.5};

std::string join(const std::vector<std::string>& args) {
    std::string line;
    for (const auto& argument : args) {
        if (!line.empty())
            line += ' ';
        line += argument;
    }
    return line;
}

bool niriAvailable() {
    return std::getenv("NIRI_SOCKET") != nullptr;
}

std::optional<std::string> resolveOutputName(const Config& config) {
    if (!config.outputName.empty())
        return config.outputName;
    const auto output = currentOutput();
    if (!output || output->name.empty())
        return std::nullopt;
    return output->name;
}

double refreshOf(std::string_view mode) {
    const auto separator = mode.find('@');
    if (separator == std::string_view::npos)
        return -1.0;
    auto text = mode.substr(separator + 1);
    const auto space = text.find(' ');
    if (space != std::string_view::npos)
        text = text.substr(0, space);
    double value{};
    const auto [pointer, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || pointer != text.data() + text.size())
        return -1.0;
    return value;
}

}

std::optional<ResolvedDisplay> resolveDisplay(const Config& config) {
    if (!config.outputName.empty() && !config.acMode.empty() && !config.batteryMode.empty()) {
        return ResolvedDisplay{
            .output = config.outputName,
            .acMode = config.acMode,
            .batteryMode = config.batteryMode,
        };
    }
    const auto output = currentOutput(config.outputName);
    if (!output)
        return std::nullopt;
    const auto defaults = displayDefaults(*output);
    if (!defaults)
        return std::nullopt;
    ResolvedDisplay resolved;
    resolved.output = config.outputName.empty() ? defaults->output : config.outputName;
    resolved.acMode = config.acMode.empty() ? defaults->acMode : config.acMode;
    resolved.batteryMode = config.batteryMode.empty() ? defaults->batteryMode : config.batteryMode;
    return resolved;
}

std::vector<std::string> modeArgs(const ResolvedDisplay& display, PowerSource source) {
    const std::string& mode = source == PowerSource::Battery ? display.batteryMode : display.acMode;
    return {"niri", "msg", "output", display.output, "mode", mode};
}

std::vector<std::string> vrrArgs(const std::string& output, bool enabled) {
    return {"niri", "msg", "output", output, "vrr", enabled ? "on" : "off"};
}

std::expected<void, Error> applyDisplay(const Config& config, PowerSource source, bool dryRun) {
    if (!niriAvailable())
        return std::unexpected(Error::Unsupported);
    const auto display = resolveDisplay(config);
    if (!display) {
        logWarn("cannot determine the output or its modes; set OUTPUT_NAME and *_MODE in the "
                "configuration");
        return std::unexpected(Error::Unsupported);
    }
    const auto mode = modeArgs(*display, source);
    const auto vrr =
        vrrArgs(display->output, source == PowerSource::Battery ? config.batteryVrr : config.acVrr);
    if (dryRun) {
        std::println("would run: {}", join(mode));
        std::println("would run: {}", join(vrr));
        return {};
    }
    if (runCommand(mode, DEFAULT_TIMEOUT) != 0) {
        logWarn("failed to set display mode {}", mode.back());
        return std::unexpected(Error::Spawn);
    }
    if (runCommand(vrr, DEFAULT_TIMEOUT) != 0)
        logWarn("failed to set variable refresh rate");
    return {};
}

std::expected<void, Error> setRefresh(const Config& config, double refreshHz, bool dryRun) {
    if (!niriAvailable())
        return std::unexpected(Error::Unsupported);
    const auto outputName = resolveOutputName(config);
    if (!outputName)
        return std::unexpected(Error::NotFound);
    const auto output = currentOutput(*outputName);
    if (!output)
        return std::unexpected(output.error());
    for (const auto& mode : output->modes) {
        const double value = refreshOf(mode);
        if (value < refreshHz - REFRESH_TOLERANCE || value > refreshHz + REFRESH_TOLERANCE)
            continue;
        const std::vector<std::string> args{"niri", "msg", "output", *outputName, "mode", mode};
        if (dryRun) {
            std::println("would run: {}", join(args));
            return {};
        }
        if (runCommand(args, DEFAULT_TIMEOUT) != 0) {
            logWarn("failed to set mode {}", mode);
            return std::unexpected(Error::Spawn);
        }
        return {};
    }
    logWarn("no mode with refresh {} Hz on {}", refreshHz, *outputName);
    return std::unexpected(Error::NotFound);
}

std::expected<void, Error> setVrr(const Config& config, bool enabled, bool dryRun) {
    if (!niriAvailable())
        return std::unexpected(Error::Unsupported);
    const auto outputName = resolveOutputName(config);
    if (!outputName)
        return std::unexpected(Error::NotFound);
    const std::vector<std::string> args = vrrArgs(*outputName, enabled);
    if (dryRun) {
        std::println("would run: {}", join(args));
        return {};
    }
    if (runCommand(args, DEFAULT_TIMEOUT) != 0) {
        logWarn("failed to set variable refresh rate");
        return std::unexpected(Error::Spawn);
    }
    return {};
}

}
