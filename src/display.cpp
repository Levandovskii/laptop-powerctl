#include "npowerctl/display.hpp"

#include <charconv>
#include <cstdlib>
#include <format>
#include <print>
#include <string>

#include "npowerctl/exec.hpp"
#include "npowerctl/log.hpp"
#include "npowerctl/niri.hpp"

namespace npowerctl {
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

} // namespace

std::vector<std::string> modeArgs(const Config& config, PowerSource source) {
    const std::string& mode = source == PowerSource::Battery ? config.batteryMode : config.acMode;
    return {"niri", "msg", "output", config.outputName, "mode", mode};
}

std::vector<std::string> vrrArgs(const Config& config, PowerSource source) {
    const bool enabled = source == PowerSource::Battery ? config.batteryVrr : config.acVrr;
    return {"niri", "msg", "output", config.outputName, "vrr", enabled ? "on" : "off"};
}

std::expected<void, Error> applyDisplay(const Config& config, PowerSource source, bool dryRun) {
    if (!niriAvailable())
        return std::unexpected(Error::Unsupported);
    if (config.outputName.empty())
        return std::unexpected(Error::Unsupported);
    const auto mode = modeArgs(config, source);
    const auto vrr = vrrArgs(config, source);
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
    const auto output = currentOutput(config.outputName);
    if (!output)
        return std::unexpected(output.error());
    for (const auto& mode : output->modes) {
        const auto separator = mode.find('@');
        if (separator == std::string::npos)
            continue;
        double value{};
        const auto text = mode.substr(separator + 1);
        const auto [pointer, error] =
            std::from_chars(text.data(), text.data() + text.size(), value);
        if (error != std::errc{} || pointer != text.data() + text.size())
            continue;
        if (value < refreshHz - REFRESH_TOLERANCE || value > refreshHz + REFRESH_TOLERANCE)
            continue;
        const std::vector<std::string> args{
            "niri",
            "msg",
            "output",
            config.outputName,
            "mode",
            mode,
        };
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
    logWarn("no mode with refresh {} Hz on {}", refreshHz, config.outputName);
    return std::unexpected(Error::NotFound);
}

std::expected<void, Error> setVrr(const Config& config, bool enabled, bool dryRun) {
    if (!niriAvailable())
        return std::unexpected(Error::Unsupported);
    const std::vector<std::string> args{
        "niri",
        "msg",
        "output",
        config.outputName,
        "vrr",
        enabled ? "on" : "off",
    };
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

} // namespace npowerctl
