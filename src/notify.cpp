#include "laptop-powerctl/notify.hpp"

#include <cstdlib>
#include <string>
#include <unistd.h>
#include <vector>

#include "laptop-powerctl/exec.hpp"
#include "laptop-powerctl/log.hpp"

namespace laptop_powerctl {

bool notifyAvailable(uid_t uid, const char* busAddress) {
    if (uid == 0)
        return false;
    return busAddress != nullptr && *busAddress != '\0';
}

std::expected<void, Error> notifySend(std::string_view summary, std::string_view body) {
    if (!notifyAvailable(geteuid(), std::getenv("DBUS_SESSION_BUS_ADDRESS")))
        return std::unexpected(Error::Unsupported);
    if (!commandExists("notify-send")) {
        logWarn("notify-send is not installed");
        return std::unexpected(Error::NotFound);
    }
    const std::vector<std::string> args{"notify-send", std::string{summary}, std::string{body}};
    if (runCommand(args, DEFAULT_TIMEOUT) != 0) {
        logWarn("notification failed");
        return std::unexpected(Error::Spawn);
    }
    return {};
}

}
