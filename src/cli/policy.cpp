#include "laptop-powerctl/cli.hpp"

#include "laptop-powerctl/log.hpp"
#include "laptop-powerctl/power.hpp"

#include <print>

namespace laptop_powerctl::cli {

std::expected<laptop_powerctl::PowerSource, laptop_powerctl::Error>
parseSource(std::string_view name, const Globals& globals) {
    if (name.empty() || name == "auto")
        return laptop_powerctl::powerSourceOf(globals.sysfsRoot);
    if (name == "ac")
        return laptop_powerctl::PowerSource::Ac;
    if (name == "battery")
        return laptop_powerctl::PowerSource::Battery;
    return std::unexpected(laptop_powerctl::Error::Usage);
}

int commandPolicy(const Globals& globals,
                  const laptop_powerctl::Config& config,
                  std::span<const std::string_view> arguments,
                  std::string_view program) {
    if (arguments.empty()) {
        std::println(stderr, "laptop-powerctl: error: missing policy subcommand");
        std::println(stderr, "usage: {} policy <apply|show> [options]", program);
        return 2;
    }
    const std::string_view subcommand = arguments.front();
    bool json{false};
    bool dryRun{false};
    std::string_view sourceName{"auto"};
    for (std::size_t index = 1; index < arguments.size(); ++index) {
        const std::string_view current = arguments[index];
        if (current == "--json") {
            json = true;
        } else if (current == "--dry-run" && subcommand == "apply") {
            dryRun = true;
        } else if (current == "--source" && index + 1 < arguments.size()) {
            sourceName = arguments[++index];
        } else {
            std::println(stderr, "laptop-powerctl: error: unknown argument \"{}\"", current);
            std::println(stderr, "usage: {} policy {} [options]", program, subcommand);
            return 2;
        }
    }
    if (subcommand == "apply" || subcommand == "show") {
        setPlanToStderr(dryRun && json);
        const auto source = parseSource(sourceName, globals);
        if (!source)
            return reportError(source.error(), "invalid power source");
        if (subcommand == "show") {
            laptop_powerctl::printPolicy(config, *source, json);
            return 0;
        }
        if (*source == laptop_powerctl::PowerSource::Unknown)
            return reportError(laptop_powerctl::Error::Unsupported,
                               "cannot determine the power source");
        const auto result =
            laptop_powerctl::applyPolicy(config, globals.sysfsRoot, *source, dryRun);
        if (json) {
            std::println(R"({{"source":"{}","ok":{},"gpu":{}}})",
                         laptop_powerctl::sourceName(*source),
                         result.has_value() ? "true" : "false",
                         gpuStateJson(globals.sysfsRoot, config));
        }
        if (!result)
            return reportError(result.error(), "cannot apply the policy");
        return 0;
    }
    std::println(stderr, "laptop-powerctl: error: unknown policy subcommand \"{}\"", subcommand);
    std::println(stderr, "usage: {} policy <apply|show> [options]", program);
    return 2;
}

}
