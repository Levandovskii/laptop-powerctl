#include "npowerctl/notify.hpp"

#include <string>
#include <vector>

#include "npowerctl/exec.hpp"
#include "npowerctl/log.hpp"

namespace npowerctl {

std::expected<void, Error> notifySend(std::string_view summary, std::string_view body) {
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

} // namespace npowerctl
