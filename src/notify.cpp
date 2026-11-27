#include "powerctl/notify.hpp"

#include <string>
#include <vector>

#include "powerctl/exec.hpp"
#include "powerctl/log.hpp"

namespace powerctl {

std::expected<void, Error> notifySend(std::string_view summary, std::string_view body) {
    if (commandExists("noctalia")) {
        const std::vector<std::string> args{
            "noctalia",
            "msg",
            "notification-show",
            std::string{summary},
            std::string{body},
        };
        if (runCommand(args, DEFAULT_TIMEOUT) == 0)
            return {};
    }
    if (commandExists("notify-send")) {
        const std::vector<std::string> args{
            "notify-send",
            std::string{summary},
            std::string{body},
        };
        if (runCommand(args, DEFAULT_TIMEOUT) == 0)
            return {};
    }
    logWarn("no notification tool available");
    return std::unexpected(Error::NotFound);
}

} // namespace powerctl
