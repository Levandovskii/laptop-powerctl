#include "laptop-powerctl/cli.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <optional>
#include <print>
#include <string>
#include <vector>

#include "laptop-powerctl/brightness.hpp"
#include "laptop-powerctl/exec.hpp"
#include "laptop-powerctl/json.hpp"
#include "laptop-powerctl/log.hpp"
#include "laptop-powerctl/paths.hpp"

namespace laptop_powerctl::cli {
namespace {

int percentOf(int current, int maximum) {
    if (maximum <= 0)
        return 100;
    const std::int64_t scaled = (static_cast<std::int64_t>(current) * 100 + maximum / 2) / maximum;
    return static_cast<int>(std::clamp<std::int64_t>(scaled, 1, 100));
}

void printBrightness(std::string_view name, int percent, int maximum, bool json) {
    if (json) {
        std::println(R"({{"device":"{}","percent":{},"max":{}}})", jsonEscape(name), percent,
                     maximum);
        return;
    }
    std::println("device: {}", name);
    std::println("brightness: {}%", percent);
}

std::expected<int, Error> parseTarget(std::string_view text, int current) {
    if (text.empty())
        return std::unexpected(Error::Usage);
    const bool relative = text.front() == '+' || text.front() == '-';
    const int sign = text.front() == '-' ? -1 : 1;
    if (relative)
        text.remove_prefix(1);
    int value{};
    const auto [pointer, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || pointer != text.data() + text.size())
        return std::unexpected(Error::Usage);
    const std::int64_t target =
        relative ? static_cast<std::int64_t>(current) + sign * value : value;
    return static_cast<int>(std::clamp<std::int64_t>(target, 1, 100));
}

}

int commandBrightness(const Globals& globals,
                      const Config& config,
                      std::span<const std::string_view> arguments,
                      std::string_view program) {
    if (arguments.empty() || arguments.front() == "--json") {
        const bool json = !arguments.empty();
        if (arguments.size() > 1) {
            std::println(stderr, "laptop-powerctl: error: unknown argument \"{}\"",
                         arguments[1]);
            return 2;
        }
        const auto device = backlightFind(globals.sysfsRoot, config.backlight);
        if (!device)
            return reportError(device.error(), "cannot find a backlight");
        printBrightness(device->name, percentOf(device->current, device->maximum), device->maximum,
                        json);
        return 0;
    }
    if (arguments.front() != "set") {
        std::println(stderr, "laptop-powerctl: error: unknown brightness subcommand \"{}\"",
                     arguments.front());
        std::println(stderr, "usage: {} brightness <set> [options]", program);
        return 2;
    }
    bool json{false};
    bool dryRun{false};
    std::optional<std::string_view> value;
    for (std::size_t index = 1; index < arguments.size(); ++index) {
        const std::string_view current = arguments[index];
        if (current == "--json") {
            json = true;
        } else if (current == "--dry-run") {
            dryRun = true;
        } else if (!value) {
            value = current;
        } else {
            std::println(stderr, "laptop-powerctl: error: unknown argument \"{}\"", current);
            return 2;
        }
    }
    if (!value) {
        std::println(stderr, "laptop-powerctl: error: missing brightness value");
        std::println(stderr, "usage: {} brightness set <percent|+step|-step>", program);
        return 2;
    }
    const auto device = backlightFind(globals.sysfsRoot, config.backlight);
    if (!device)
        return reportError(device.error(), "cannot find a backlight");
    const int current = percentOf(device->current, device->maximum);
    const auto target = parseTarget(*value, current);
    if (!target) {
        std::println(stderr, "laptop-powerctl: error: invalid brightness value \"{}\"", *value);
        return 2;
    }
    if (dryRun) {
        std::println("would set brightness {}% on {}", *target, device->name);
        return 0;
    }
    const std::vector<std::string> command{helperExecutable().string(),
                                           "brightness-set",
                                           device->name,
                                           std::to_string(*target)};
    if (runCommandInherit(command, std::chrono::milliseconds{10000}) != 0)
        return reportError(Error::Spawn, "cannot set the brightness");
    if (json)
        printBrightness(device->name, *target, device->maximum, true);
    else if (!quiet())
        std::println("brightness: {}%", *target);
    return 0;
}

}
