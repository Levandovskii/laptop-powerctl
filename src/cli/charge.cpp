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

struct ChargeReport {
    std::optional<std::string> device;
    std::optional<int> limit;
    std::optional<int> start;
    std::optional<bool> conservation;
    std::optional<std::string> conservationDevice;
};

std::string jsonText(const std::optional<std::string>& value) {
    return value ? "\"" + jsonEscape(*value) + "\"" : "null";
}

template <typename T> std::string jsonNumber(const std::optional<T>& value) {
    return value ? std::to_string(*value) : "null";
}

std::string_view jsonBool(const std::optional<bool>& value) {
    if (!value)
        return "null";
    return *value ? "true" : "false";
}

void printCharge(const ChargeReport& report, bool json) {
    if (json) {
        std::println(
            R"({{"device":{},"limit":{},"start":{},"conservation":{},"conservation_device":{}}})",
            jsonText(report.device),
            jsonNumber(report.limit),
            jsonNumber(report.start),
            jsonBool(report.conservation),
            jsonText(report.conservationDevice));
        return;
    }
    if (report.device)
        std::println("device: {}", *report.device);
    std::println("limit: {}",
                 report.limit ? std::to_string(*report.limit) + "%" : std::string{"not supported"});
    if (report.start)
        std::println("start: {}%", *report.start);
    if (report.conservation)
        std::println("conservation: {}", *report.conservation ? "on" : "off");
}

ChargeReport reportOf(const std::optional<ChargeDevice>& battery,
                      const std::optional<ConservationDevice>& conservation) {
    ChargeReport report;
    if (battery) {
        report.device = battery->name;
        report.limit = battery->limit;
        report.start = battery->start;
    }
    if (conservation) {
        report.conservation = conservation->enabled;
        report.conservationDevice = conservation->name;
    }
    return report;
}

std::optional<ChargeDevice> batteryFound(const std::filesystem::path& sysfsRoot) {
    auto device = chargeDevice(sysfsRoot);
    if (!device)
        return std::nullopt;
    return *device;
}

std::optional<ConservationDevice> conservationFound(const std::filesystem::path& sysfsRoot) {
    auto device = conservationDevice(sysfsRoot);
    if (!device)
        return std::nullopt;
    return *device;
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

namespace {

struct ChargeOptions {
    std::string_view subcommand{"show"};
    bool json{false};
    bool dryRun{false};
    std::optional<std::string_view> value;
};

std::optional<ChargeOptions> parseChargeOptions(std::span<const std::string_view> arguments,
                                                std::string_view program) {
    ChargeOptions options;
    std::size_t index{0};
    if (!arguments.empty() && !arguments.front().starts_with('-')) {
        options.subcommand = arguments.front();
        index = 1;
    }
    if (options.subcommand != "show" && options.subcommand != "set") {
        std::println(
            stderr, "laptop-powerctl: error: unknown charge subcommand \"{}\"", options.subcommand);
        std::println(stderr, "usage: {} charge [--json] | charge set <percent|on|off>", program);
        return std::nullopt;
    }
    for (; index < arguments.size(); ++index) {
        const std::string_view current = arguments[index];
        if (current == "--json") {
            options.json = true;
        } else if (current == "--dry-run" && options.subcommand == "set") {
            options.dryRun = true;
        } else if (!options.value && options.subcommand == "set") {
            options.value = current;
        } else {
            std::println(stderr, "laptop-powerctl: error: unknown argument \"{}\"", current);
            std::println(stderr, "usage: {} charge {} [options]", program, options.subcommand);
            return std::nullopt;
        }
    }
    return options;
}

int chargeShow(const Globals& globals,
               const std::optional<ConservationDevice>& conservation,
               bool json) {
    const auto battery = chargeDevice(globals.sysfsRoot);
    if (!battery)
        return reportError(battery.error(), "cannot read the charge limit");
    printCharge(reportOf(*battery, conservation), json);
    return 0;
}

int chargeSetConservation(const Globals& globals,
                          const std::optional<ConservationDevice>& conservation,
                          bool enable,
                          bool dryRun,
                          bool json) {
    if (!conservation)
        return reportError(Error::Unsupported, "this machine has no conservation mode");
    if (dryRun) {
        printPlan("would set conservation mode {}", enable ? "on" : "off");
        if (json)
            printCharge(reportOf(batteryFound(globals.sysfsRoot), conservation), true);
        return 0;
    }
    const std::vector<std::string> command{
        helperExecutable().string(),
        "conservation-set",
        conservation->name,
        enable ? "on" : "off",
    };
    if (runCommandInherit(command, std::chrono::milliseconds{10000}) != 0)
        return reportError(Error::Spawn, "cannot set the conservation mode");
    ChargeReport report =
        reportOf(batteryFound(globals.sysfsRoot), conservationFound(globals.sysfsRoot));
    if (!report.conservation)
        report.conservation = enable;
    if (json) {
        printCharge(report, true);
    } else if (!quiet()) {
        std::println("conservation: {}", *report.conservation ? "on" : "off");
    }
    return 0;
}

int chargeSetPercent(const Globals& globals,
                     const std::optional<ConservationDevice>& conservation,
                     int percent,
                     bool dryRun,
                     bool json) {
    const auto battery = chargeDevice(globals.sysfsRoot);
    if (!battery)
        return reportError(battery.error(), "cannot read the charge limit");
    if (!battery->limit)
        return reportError(Error::Unsupported, "the battery has no charge threshold");
    if (dryRun) {
        printPlan("would set charge limit {}% on {}", percent, battery->name);
        if (json)
            printCharge(reportOf(std::optional<ChargeDevice>{*battery}, conservation), true);
        return 0;
    }
    const std::vector<std::string> command{
        helperExecutable().string(),
        "charge-set",
        battery->name,
        std::to_string(percent),
    };
    if (runCommandInherit(command, std::chrono::milliseconds{10000}) != 0)
        return reportError(Error::Spawn, "cannot set the charge limit");
    ChargeReport report =
        reportOf(batteryFound(globals.sysfsRoot), conservationFound(globals.sysfsRoot));
    if (!report.limit)
        report.limit = percent;
    if (json) {
        printCharge(report, true);
    } else if (!quiet()) {
        std::println("charge limit: {}%", *report.limit);
    }
    return 0;
}

}

int commandCharge(const Globals& globals,
                  const Config& config,
                  std::span<const std::string_view> arguments,
                  std::string_view program) {
    (void)config;
    const auto options = parseChargeOptions(arguments, program);
    if (!options)
        return 2;
    setPlanToStderr(options->dryRun && options->json);
    const auto conservation = conservationFound(globals.sysfsRoot);
    if (options->subcommand == "show")
        return chargeShow(globals, conservation, options->json);
    if (!options->value) {
        std::println(stderr, "laptop-powerctl: error: missing charge value");
        std::println(stderr, "usage: {} charge set <percent|on|off> [--dry-run] [--json]", program);
        return 2;
    }
    if (*options->value == "on" || *options->value == "off") {
        return chargeSetConservation(
            globals, conservation, *options->value == "on", options->dryRun, options->json);
    }
    const auto percent = parsePercent(*options->value);
    if (!percent) {
        std::println(
            stderr, "laptop-powerctl: error: invalid charge value \"{}\"", *options->value);
        return 2;
    }
    return chargeSetPercent(globals, conservation, *percent, options->dryRun, options->json);
}

}
