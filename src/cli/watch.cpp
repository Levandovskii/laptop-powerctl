#include "niri-powerctl/cli.hpp"

#include "niri-powerctl/color.hpp"
#include "niri-powerctl/watch.hpp"

#include <print>

namespace niri_powerctl::cli {

int commandWatch(const Globals& globals,
                 const niri_powerctl::Config& config,
                 std::span<const std::string_view> arguments,
                 std::string_view program) {
    if (!arguments.empty() && arguments.front() == "status") {
        if (arguments.size() > 1) {
            std::println(stderr, "usage: {} watch status", program);
            return 2;
        }
        if (const auto pid = niri_powerctl::watchRunning(niri_powerctl::watchLockPath()))
            std::println("running: {} pid {}",
                         niri_powerctl::markerOn(),
                         niri_powerctl::paintOut(std::to_string(*pid), niri_powerctl::COLOR_GREEN));
        else
            std::println("running: {} no", niri_powerctl::markerOff());
        return 0;
    }
    bool once{false};
    for (const auto& current : arguments) {
        if (current == "--once") {
            once = true;
        } else if (current == "reload") {
            const auto result = niri_powerctl::watchReload(niri_powerctl::watchLockPath());
            if (!result) {
                if (result.error() == niri_powerctl::Error::NotFound)
                    return reportError(result.error(), "no running watch instance");
                return reportError(result.error(), "cannot signal the watch instance");
            }
            return 0;
        } else {
            std::println(stderr, "niri-powerctl: error: unknown argument \"{}\"", current);
            std::println(stderr, "usage: {} watch [--once] | watch reload", program);
            return 2;
        }
    }
    const auto result = niri_powerctl::runWatch(config, globals.layers, globals.sysfsRoot, once);
    if (!result) {
        if (result.error() == niri_powerctl::Error::Busy)
            return reportError(result.error(), "another watch instance is already running");
        return reportError(result.error(), "watch failed");
    }
    return 0;
}

}
