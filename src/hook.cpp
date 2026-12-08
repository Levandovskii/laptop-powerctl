#include "laptop-powerctl/hook.hpp"

#include <print>
#include <string>
#include <string_view>
#include <vector>

#include "laptop-powerctl/exec.hpp"

namespace laptop_powerctl {

HookResult runHook(std::string_view command, std::chrono::milliseconds timeout) {
    if (command.empty())
        return HookResult{};
    const std::vector<std::string> args{"/bin/sh", "-c", std::string{command}};
    const auto captured = runCaptured(args, timeout);
    if (!captured)
        return HookResult{-1, timeout.count() > 0, {}};
    return HookResult{captured->status, false, captured->text};
}

bool hookRunsAsUser(uid_t effectiveUid) {
    return effectiveUid != 0;
}

std::string capHookOutput(std::string_view output, std::size_t limit) {
    if (output.size() <= limit)
        return std::string{output};
    std::string text{output.substr(0, limit)};
    text += HOOK_TRUNCATED_MARKER;
    text += '\n';
    return text;
}

void printHookOutput(std::string_view output) {
    const std::string text{capHookOutput(output)};
    std::string_view view{text};
    while (!view.empty()) {
        const auto end = view.find('\n');
        std::println(stderr, "hook: {}", view.substr(0, end));
        if (end == std::string_view::npos)
            break;
        view.remove_prefix(end + 1);
    }
}

}
