#include "laptop-powerctl/cli.hpp"

#include <charconv>
#include <chrono>
#include <expected>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <vector>

#include "laptop-powerctl/charge.hpp"
#include "laptop-powerctl/exec.hpp"
#include "laptop-powerctl/json.hpp"
#include "laptop-powerctl/log.hpp"
#include "laptop-powerctl/paths.hpp"

namespace laptop_powerctl::cli {
namespace {

void printCharge(const ChargeDevice& device, int limit, bool json) {
    if (json) {
        const std::string start = device.start ? std::to_string(*device.start) : "null";
        std::println(
            R"({{"device":"{}","limit":{},"start":{}}})", jsonEscape(device.name), limit, start);
        return;
    }
    std::println("device: {}", device.name);
    std::println("limit: {}%", limit);
    if (device.start)
        std::println("start: {}%", *device.start);
}

std::expected<int, Error> parsePercent(std::string_view text) {
    int value{};
    const auto [pointer, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || pointer != text.data() + text.size())
        return std::unexpected(Error::Usage);
    if (value < 1 || value > 100)
        return std::unexpected(Error::Usage);
    return value;
}

}

int commandCharge(const Globals& globals,
                  const Config& config,
                  std::span<const std::string_view> arguments,
                  std::string_view program) {
    (void)config;
    std::string_view subcommand{"show"};
    std::size_t index{0};
    if (!arguments.empty() && !arguments.front().starts_with('-')) {
        subcommand = arguments.front();
        index = 1;
    }
    if (subcommand != "show" && subcommand != "set") {
        std::println(
            stderr, "laptop-powerctl: error: unknown charge subcommand \"{}\"", subcommand);
        std::println(stderr, "usage: {} charge [--json] | charge set <percent>", program);
        return 2;
    }
    bool json{false};
    bool dryRun{false};
    std::optional<std::string_view> value;
    for (; index < arguments.size(); ++index) {
        const std::string_view current = arguments[index];
        if (current == "--json") {
            json = true;
        } else if (current == "--dry-run" && subcommand == "set") {
            dryRun = true;
        } else if (!value && subcommand == "set") {
            value = current;
        } else {
            std::println(stderr, "laptop-powerctl: error: unknown argument \"{}\"", current);
            std::println(stderr, "usage: {} charge {} [options]", program, subcommand);
            return 2;
        }
    }
    if (subcommand == "show") {
        const auto device = chargeDevice(globals.sysfsRoot);
        if (!device)
            return reportError(device.error(), "cannot read the charge limit");
        printCharge(*device, device->limit, json);
        return 0;
    }
    if (!value) {
        std::println(stderr, "laptop-powerctl: error: missing charge percentage");
        std::println(stderr, "usage: {} charge set <percent> [--dry-run] [--json]", program);
        return 2;
    }
    const auto percent = parsePercent(*value);
    if (!percent) {
        std::println(stderr, "laptop-powerctl: error: invalid charge percentage \"{}\"", *value);
        return 2;
    }
    const auto device = chargeDevice(globals.sysfsRoot);
    if (!device)
        return reportError(device.error(), "cannot read the charge limit");
    if (dryRun) {
        std::println("would set charge limit {}% on {}", *percent, device->name);
        return 0;
    }
    const std::vector<std::string> command{
        helperExecutable().string(), "charge-set", device->name, std::to_string(*percent)};
    if (runCommandInherit(command, std::chrono::milliseconds{10000}) != 0)
        return reportError(Error::Spawn, "cannot set the charge limit");
    if (json) {
        const auto updated = chargeDevice(globals.sysfsRoot);
        printCharge(updated ? *updated : *device, *percent, true);
    } else if (!quiet()) {
        std::println("charge limit: {}%", *percent);
    }
    return 0;
}

}
