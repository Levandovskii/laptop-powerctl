#include "laptop-powerctl/cli.hpp"

#include "laptop-powerctl/color.hpp"
#include "laptop-powerctl/watch.hpp"

#include <print>
#include <sys/prctl.h>

namespace laptop_powerctl::cli {

int commandWatch(const Globals& globals,
                 const laptop_powerctl::Config& config,
                 std::span<const std::string_view> arguments,
                 std::string_view program) {
    if (!arguments.empty() && arguments.front() == "status") {
        bool json{false};
        for (std::size_t index = 1; index < arguments.size(); ++index) {
            if (arguments[index] == "--json") {
                json = true;
            } else {
                std::println(
                    stderr, "laptop-powerctl: error: unknown argument \"{}\"", arguments[index]);
                std::println(stderr, "usage: {} watch status [--json]", program);
                return 2;
            }
        }
        const auto lockPath = laptop_powerctl::watchLockPath();
        if (!lockPath)
            return reportError(lockPath.error(), "cannot resolve the watch lock path");
        const auto pid = laptop_powerctl::watchRunning(*lockPath);
        if (json) {
            if (pid)
                std::println("{{\"running\":true,\"pid\":{}}}", *pid);
            else
                std::println("{{\"running\":false,\"pid\":null}}");
        } else if (pid) {
            std::println(
                "running: {} pid {}",
                laptop_powerctl::markerOn(),
                laptop_powerctl::paintOut(std::to_string(*pid), laptop_powerctl::COLOR_GREEN));
        } else {
            std::println("running: {} no", laptop_powerctl::markerOff());
        }
        return 0;
    }
    if (!arguments.empty() && arguments.front() == "reload") {
        if (arguments.size() > 1) {
            std::println(stderr, "laptop-powerctl: error: unknown argument \"{}\"", arguments[1]);
            std::println(stderr, "usage: {} watch [--once] | watch reload", program);
            return 2;
        }
        const auto lockPath = laptop_powerctl::watchLockPath();
        if (!lockPath)
            return reportError(lockPath.error(), "cannot resolve the watch lock path");
        const auto result = laptop_powerctl::watchReload(*lockPath);
        if (!result) {
            if (result.error() == laptop_powerctl::Error::NotFound)
                return reportError(result.error(), "no running watch instance");
            return reportError(result.error(), "cannot signal the watch instance");
        }
        return 0;
    }
    bool once{false};
    for (const auto& current : arguments) {
        if (current == "--once") {
            once = true;
        } else {
            std::println(stderr, "laptop-powerctl: error: unknown argument \"{}\"", current);
            std::println(stderr, "usage: {} watch [--once] | watch reload", program);
            return 2;
        }
    }
    ::prctl(PR_SET_NAME, "laptop-powerctl", 0, 0, 0);
    const auto result = laptop_powerctl::runWatch(config, globals.layers, globals.sysfsRoot, once);
    if (!result) {
        if (result.error() == laptop_powerctl::Error::Busy)
            return reportError(result.error(), "another watch instance is already running");
        return reportError(result.error(), "watch failed");
    }
    return 0;
}

}
