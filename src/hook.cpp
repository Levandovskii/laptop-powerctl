#include "laptop-powerctl/hook.hpp"

#include <algorithm>
#include <cstdlib>
#include <print>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

#include "laptop-powerctl/exec.hpp"
#include "laptop-powerctl/log.hpp"

namespace laptop_powerctl {
namespace {

std::filesystem::path homeDirectory() {
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0')
        return home;
    return "/";
}

HookState entryState(const std::filesystem::directory_entry& entry) {
    const auto name = entry.path().filename().string();
    if (name.starts_with('.'))
        return HookState::Skipped;
    std::error_code error;
    const auto status = std::filesystem::status(entry.path(), error);
    if (error || !std::filesystem::is_regular_file(status))
        return HookState::Skipped;
    if (::access(entry.path().c_str(), X_OK) != 0)
        return HookState::NotExecutable;
    return HookState::Ok;
}

}

std::filesystem::path hooksDirectory() {
    if (const char* override = std::getenv("LAPTOP_POWERCTL_HOOKS_DIR");
        override != nullptr && *override != '\0')
        return override;
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg != nullptr && *xdg != '\0')
        return std::filesystem::path{xdg} / "laptop-powerctl" / "hooks.d";
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0')
        return std::filesystem::path{home} / ".config" / "laptop-powerctl" / "hooks.d";
    return {};
}

std::vector<HookEntry> listHooks(const std::filesystem::path& directory) {
    std::vector<HookEntry> entries;
    if (directory.empty())
        return entries;
    std::error_code error;
    std::filesystem::directory_iterator iterator{directory, error};
    if (error)
        return entries;
    for (const auto& entry : iterator) {
        HookEntry hook;
        hook.name = entry.path().filename().string();
        hook.path = entry.path();
        hook.state = entryState(entry);
        entries.push_back(std::move(hook));
    }
    std::sort(entries.begin(), entries.end(), [](const auto& left, const auto& right) {
        return left.name < right.name;
    });
    return entries;
}

HookResult runHookFile(const std::filesystem::path& path,
                       std::chrono::milliseconds timeout,
                       const std::vector<std::pair<std::string, std::string>>& environment) {
    SpawnOptions options;
    options.workingDirectory = homeDirectory();
    options.environment = environment;
    options.ownProcessGroup = true;
    options.maxOutputBytes = HOOK_OUTPUT_LIMIT;
    const std::vector<std::string> args{path.string()};
    const auto captured = runCaptured(args, timeout, options);
    if (!captured) {
        HookResult result;
        result.status = -1;
        if (captured.error() == Error::Timeout)
            result.timedOut = true;
        else
            result.spawnFailed = true;
        return result;
    }
    std::string text = captured->text;
    if (captured->truncated) {
        text += HOOK_TRUNCATED_MARKER;
        text += '\n';
    }
    HookResult result;
    result.status = captured->status;
    result.output = std::move(text);
    return result;
}

HookReport runHooks(const Config& config, std::string_view event, bool dryRun, uid_t effectiveUid) {
    HookReport report;
    if (event != "ac" && event != "battery")
        return report;
    const auto entries = listHooks(hooksDirectory());
    for (const auto& entry : entries) {
        if (entry.state == HookState::Ok)
            ++report.total;
    }
    if (report.total == 0 || !hookRunsAsUser(effectiveUid))
        return report;
    if (dryRun) {
        for (const auto& entry : entries) {
            if (entry.state == HookState::Ok)
                printPlan("would run hook: {}", entry.name);
        }
        return report;
    }
    report.executed = true;
    const bool onAc = event == "ac";
    const std::vector<std::pair<std::string, std::string>> environment{
        {"LAPTOP_POWERCTL_EVENT", std::string{event}},
        {"LAPTOP_POWERCTL_PROFILE", onAc ? config.acProfile : config.batteryProfile},
        {"LAPTOP_POWERCTL_GPU", onAc ? config.acGpu : config.batteryGpu},
    };
    const auto timeout = std::chrono::seconds{config.hookTimeout};
    for (const auto& entry : entries) {
        if (entry.state != HookState::Ok)
            continue;
        const auto result = runHookFile(entry.path, timeout, environment);
        printHookOutput(entry.name, result.output);
        if (result.timedOut) {
            logWarn("hook {} timed out after {} s", entry.name, config.hookTimeout);
            report.failed = true;
        } else if (result.spawnFailed) {
            logWarn("hook {} could not start", entry.name);
            report.failed = true;
        } else if (result.status != 0) {
            logWarn("hook {} exited with status {}", entry.name, result.status);
            report.failed = true;
        }
    }
    return report;
}

std::string_view hookStateName(HookState state) {
    switch (state) {
    case HookState::Ok:
        return "ok";
    case HookState::NotExecutable:
        return "not executable";
    case HookState::Skipped:
        return "skipped";
    }
    return "skipped";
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

void printHookOutput(std::string_view name, std::string_view output) {
    const std::string text{capHookOutput(output)};
    std::string_view view{text};
    while (!view.empty()) {
        const auto end = view.find('\n');
        std::println(stderr, "hook {}: {}", name, view.substr(0, end));
        if (end == std::string_view::npos)
            break;
        view.remove_prefix(end + 1);
    }
}

}
