#include "npowerctl/cli.hpp"

#include "npowerctl/color.hpp"
#include "npowerctl/watch.hpp"

#include <print>

namespace npowerctl::cli {

int commandWatch(const Globals& globals,
                 const npowerctl::Config& config,
                 std::span<const std::string_view> arguments,
                 std::string_view program) {
    if (!arguments.empty() && arguments.front() == "status") {
        if (arguments.size() > 1) {
            std::println(stderr, "usage: {} watch status", program);
            return 2;
        }
        if (const auto pid = npowerctl::watchRunning(npowerctl::watchLockPath()))
            std::println("running: {} pid {}",
                         npowerctl::markerOn(),
                         npowerctl::paintOut(std::to_string(*pid), npowerctl::COLOR_GREEN));
        else
            std::println("running: {} no", npowerctl::markerOff());
        return 0;
    }
    bool once{false};
    for (const auto& current : arguments) {
        if (current == "--once") {
            once = true;
        } else if (current == "reload") {
            const auto result = npowerctl::watchReload(npowerctl::watchLockPath());
            if (!result) {
                if (result.error() == npowerctl::Error::NotFound)
                    return reportError(result.error(), "no running watch instance");
                return reportError(result.error(), "cannot signal the watch instance");
            }
            return 0;
        } else {
            std::println(stderr, "npowerctl: error: unknown argument \"{}\"", current);
            std::println(stderr, "usage: {} watch [--once] | watch reload", program);
            return 2;
        }
    }
    const auto result = npowerctl::runWatch(config, globals.sysfsRoot, once);
    if (!result) {
        if (result.error() == npowerctl::Error::Busy)
            return reportError(result.error(), "another watch instance is already running");
        return reportError(result.error(), "watch failed");
    }
    return 0;
}

} // namespace npowerctl::cli
