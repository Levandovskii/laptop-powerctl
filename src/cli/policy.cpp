#include "niri-powerctl/cli.hpp"

#include "niri-powerctl/power.hpp"

#include <print>

namespace niri_powerctl::cli {

std::expected<niri_powerctl::PowerSource, niri_powerctl::Error>
parseSource(std::string_view name, const Globals& globals) {
    if (name.empty() || name == "auto")
        return niri_powerctl::powerSourceOf(globals.sysfsRoot);
    if (name == "ac")
        return niri_powerctl::PowerSource::Ac;
    if (name == "battery")
        return niri_powerctl::PowerSource::Battery;
    return std::unexpected(niri_powerctl::Error::Usage);
}

int commandPolicy(const Globals& globals,
                  const niri_powerctl::Config& config,
                  std::span<const std::string_view> arguments,
                  std::string_view program) {
    if (arguments.empty()) {
        std::println(stderr, "niri-powerctl: error: missing policy subcommand");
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
        } else if (current == "--dry-run") {
            dryRun = true;
        } else if (current == "--source" && index + 1 < arguments.size()) {
            sourceName = arguments[++index];
        } else {
            std::println(stderr, "niri-powerctl: error: unknown argument \"{}\"", current);
            std::println(stderr, "usage: {} policy {} [options]", program, subcommand);
            return 2;
        }
    }
    if (subcommand == "apply" || subcommand == "show") {
        const auto source = parseSource(sourceName, globals);
        if (!source)
            return reportError(source.error(), "invalid power source");
        if (subcommand == "show") {
            niri_powerctl::printPolicy(config, *source, json);
            return 0;
        }
        const auto result = niri_powerctl::applyPolicy(config, globals.sysfsRoot, *source, dryRun);
        if (!result)
            return reportError(result.error(), "cannot apply the policy");
        return 0;
    }
    std::println(stderr, "niri-powerctl: error: unknown policy subcommand \"{}\"", subcommand);
    std::println(stderr, "usage: {} policy <apply|show> [options]", program);
    return 2;
}

}
