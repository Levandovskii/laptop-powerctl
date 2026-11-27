#include "powerctl/cli.hpp"

#include "powerctl/color.hpp"
#include "powerctl/watch.hpp"

#include <print>

namespace powerctl::cli {

int commandWatch(const Globals& globals,
                 const powerctl::Config& config,
                 std::span<const std::string_view> arguments,
                 std::string_view program) {
    if (!arguments.empty() && arguments.front() == "status") {
        if (arguments.size() > 1) {
            std::println(stderr, "usage: {} watch status", program);
            return 2;
        }
        if (const auto pid = powerctl::watchRunning(powerctl::watchLockPath()))
            std::println("running: {} pid {}",
                         powerctl::markerOn(),
                         powerctl::paintOut(std::to_string(*pid), powerctl::COLOR_GREEN));
        else
            std::println("running: {} no", powerctl::markerOff());
        return 0;
    }
    bool once{false};
    for (const auto& current : arguments) {
        if (current == "--once") {
            once = true;
        } else if (current == "reload") {
            const auto result = powerctl::watchReload(powerctl::watchLockPath());
            if (!result) {
                if (result.error() == powerctl::Error::NotFound)
                    return reportError(result.error(), "no running watch instance");
                return reportError(result.error(), "cannot signal the watch instance");
            }
            return 0;
        } else {
            std::println(stderr, "powerctl: error: unknown argument \"{}\"", current);
            std::println(stderr, "usage: {} watch [--once] | watch reload", program);
            return 2;
        }
    }
    const auto result = powerctl::runWatch(config, globals.sysfsRoot, once);
    if (!result) {
        if (result.error() == powerctl::Error::Busy)
            return reportError(result.error(), "another watch instance is already running");
        return reportError(result.error(), "watch failed");
    }
    return 0;
}

} // namespace powerctl::cli
