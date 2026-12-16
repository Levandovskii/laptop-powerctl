#include "laptop-powerctl/exec.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <poll.h>
#include <spawn.h>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace laptop_powerctl {
namespace {

constexpr auto POLL_SLICE = std::chrono::milliseconds{50};
constexpr auto TERM_GRACE = std::chrono::milliseconds{500};

std::vector<char*> toArgv(std::span<const std::string> args) {
    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (const auto& argument : args)
        argv.push_back(const_cast<char*>(argument.c_str()));
    argv.push_back(nullptr);
    return argv;
}

std::vector<std::string>
mergedEnvironment(const std::vector<std::pair<std::string, std::string>>& overrides) {
    std::vector<std::string> entries;
    for (char** current = environ; current != nullptr && *current != nullptr; ++current)
        entries.emplace_back(*current);
    for (const auto& [key, value] : overrides) {
        std::string entry = key;
        entry += '=';
        entry += value;
        const std::string prefix = key + "=";
        const auto existing = std::ranges::find_if(
            entries, [&](const auto& text) { return text.starts_with(prefix); });
        if (existing == entries.end())
            entries.push_back(entry);
        else
            *existing = entry;
    }
    return entries;
}

std::vector<char*> toEnvp(std::vector<std::string>& entries) {
    std::vector<char*> envp;
    envp.reserve(entries.size() + 1);
    for (auto& entry : entries)
        envp.push_back(const_cast<char*>(entry.c_str()));
    envp.push_back(nullptr);
    return envp;
}

int spawnChild(pid_t& pid,
               std::span<const std::string> args,
               posix_spawn_file_actions_t* actions,
               bool ownGroup,
               char* const* environment = environ,
               const sigset_t* childMask = nullptr) {
    auto argv = toArgv(args);
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    unsigned short flags = 0;
    if (ownGroup)
        flags |= POSIX_SPAWN_SETPGROUP;
    if (childMask != nullptr)
        flags |= POSIX_SPAWN_SETSIGMASK;
    if (flags != 0)
        posix_spawnattr_setflags(&attributes, static_cast<short>(flags));
    if (ownGroup)
        posix_spawnattr_setpgroup(&attributes, 0);
    if (childMask != nullptr)
        posix_spawnattr_setsigmask(&attributes, childMask);
    const int result = posix_spawnp(&pid, argv[0], actions, &attributes, argv.data(), environment);
    posix_spawnattr_destroy(&attributes);
    return result;
}

void signalChild(pid_t pid, int signal, bool group) {
    if (group)
        kill(-pid, signal);
    else
        kill(pid, signal);
}

int exitStatusOf(int status) {
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);
    return -1;
}

struct ReadOutput {
    std::string text;
    bool truncated{false};
};

int waitForChild(pid_t pid,
                 std::chrono::milliseconds timeout,
                 bool group,
                 CommandFinished onFinished = nullptr) {
    if (timeout.count() <= 0) {
        int status = 0;
        while (waitpid(pid, &status, 0) == -1) {
            if (errno != EINTR)
                return -1;
        }
        if (onFinished != nullptr)
            onFinished(pid, group);
        return exitStatusOf(status);
    }
    std::chrono::milliseconds waited{0};
    while (waited < timeout) {
        int status = 0;
        if (waitpid(pid, &status, WNOHANG) == pid) {
            if (onFinished != nullptr)
                onFinished(pid, group);
            return exitStatusOf(status);
        }
        std::this_thread::sleep_for(POLL_SLICE);
        waited += POLL_SLICE;
    }
    signalChild(pid, SIGTERM, group);
    std::chrono::milliseconds grace{0};
    while (grace < TERM_GRACE) {
        if (waitpid(pid, nullptr, WNOHANG) == pid) {
            if (onFinished != nullptr)
                onFinished(pid, group);
            return -1;
        }
        std::this_thread::sleep_for(POLL_SLICE);
        grace += POLL_SLICE;
    }
    signalChild(pid, SIGKILL, group);
    waitpid(pid, nullptr, 0);
    if (onFinished != nullptr)
        onFinished(pid, group);
    return -1;
}

}

int runCommand(std::span<const std::string> args, std::chrono::milliseconds timeout) {
    if (args.empty())
        return -1;
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    pid_t pid = 0;
    const int spawnResult = spawnChild(pid, args, &actions, true);
    posix_spawn_file_actions_destroy(&actions);
    if (spawnResult != 0)
        return -1;
    return waitForChild(pid, timeout, true);
}

int runCommandInherit(std::span<const std::string> args, std::chrono::milliseconds timeout) {
    if (args.empty())
        return -1;
    pid_t pid = 0;
    if (spawnChild(pid, args, nullptr, true) != 0)
        return -1;
    return waitForChild(pid, timeout, true);
}

std::expected<int, Error> runCommandStatus(std::span<const std::string> args,
                                           std::chrono::milliseconds timeout,
                                           CommandStarted onStarted,
                                           CommandFinished onFinished) {
    if (args.empty())
        return std::unexpected(Error::Usage);
    const bool ownGroup = timeout.count() > 0;
    const bool blockSignals = onStarted != nullptr;
    sigset_t previousMask{};
    if (blockSignals) {
        sigset_t blocked{};
        sigemptyset(&blocked);
        sigaddset(&blocked, SIGINT);
        sigaddset(&blocked, SIGTERM);
        if (sigprocmask(SIG_BLOCK, &blocked, &previousMask) != 0)
            return std::unexpected(Error::Spawn);
    }
    pid_t pid = 0;
    const sigset_t* childMask = blockSignals ? &previousMask : nullptr;
    if (spawnChild(pid, args, nullptr, ownGroup, environ, childMask) != 0) {
        if (blockSignals)
            sigprocmask(SIG_SETMASK, &previousMask, nullptr);
        return std::unexpected(Error::Spawn);
    }
    if (onStarted != nullptr)
        onStarted(pid, ownGroup);
    if (blockSignals)
        sigprocmask(SIG_SETMASK, &previousMask, nullptr);
    const int status = waitForChild(pid, timeout, ownGroup, onFinished);
    if (status < 0)
        return std::unexpected(Error::Spawn);
    return status;
}

void terminateChild(pid_t pid, bool group) {
    signalChild(pid, SIGTERM, group);
    std::chrono::milliseconds grace{0};
    while (grace < TERM_GRACE) {
        if (waitpid(pid, nullptr, WNOHANG) == pid)
            return;
        std::this_thread::sleep_for(POLL_SLICE);
        grace += POLL_SLICE;
    }
    signalChild(pid, SIGKILL, group);
    waitpid(pid, nullptr, 0);
}

std::expected<int, Error> pollSlice(std::chrono::steady_clock::time_point deadline, bool endless) {
    if (endless)
        return -1;
    const auto remaining = deadline - std::chrono::steady_clock::now();
    if (remaining <= std::chrono::milliseconds::zero())
        return std::unexpected(Error::Timeout);
    const auto wait =
        std::min(std::chrono::duration_cast<std::chrono::milliseconds>(remaining), POLL_SLICE);
    const int slice = static_cast<int>(wait.count());
    return slice <= 0 ? 1 : slice;
}

void appendOutput(std::string& text,
                  std::string_view chunk,
                  std::size_t maxOutputBytes,
                  bool& truncated) {
    if (maxOutputBytes == 0) {
        text.append(chunk);
        return;
    }
    if (text.size() >= maxOutputBytes) {
        truncated = true;
        return;
    }
    const auto take = std::min(maxOutputBytes - text.size(), chunk.size());
    text.append(chunk.substr(0, take));
    if (take < chunk.size())
        truncated = true;
}

std::expected<ReadOutput, Error> readAll(int fileDescriptor,
                                         pid_t pid,
                                         std::chrono::milliseconds timeout,
                                         bool group,
                                         std::size_t maxOutputBytes) {
    std::string text;
    bool truncated{false};
    std::array<char, 4096> buffer{};
    const bool endless = timeout.count() <= 0;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        const auto slice = pollSlice(deadline, endless);
        if (!slice) {
            terminateChild(pid, group);
            return std::unexpected(slice.error());
        }
        pollfd descriptor{};
        descriptor.fd = fileDescriptor;
        descriptor.events = POLLIN;
        const int ready = poll(&descriptor, 1, *slice);
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            terminateChild(pid, group);
            return std::unexpected(Error::Spawn);
        }
        if (ready == 0)
            continue;
        const ssize_t length = read(descriptor.fd, buffer.data(), buffer.size());
        if (length > 0) {
            appendOutput(text,
                         std::string_view{buffer.data(), static_cast<std::size_t>(length)},
                         maxOutputBytes,
                         truncated);
            continue;
        }
        if (length == 0)
            return ReadOutput{.text = std::move(text), .truncated = truncated};
        if (errno == EINTR || errno == EAGAIN)
            continue;
        terminateChild(pid, group);
        return std::unexpected(Error::Spawn);
    }
}

std::expected<CommandOutput, Error> runCaptured(std::span<const std::string> args,
                                                std::chrono::milliseconds timeout,
                                                const SpawnOptions& options) {
    if (args.empty())
        return std::unexpected(Error::Usage);
    std::array<int, 2> descriptors{};
    if (pipe2(descriptors.data(), O_CLOEXEC) != 0)
        return std::unexpected(Error::Io);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    const auto fail = [&](Error error) -> std::expected<CommandOutput, Error> {
        posix_spawn_file_actions_destroy(&actions);
        close(descriptors[0]);
        close(descriptors[1]);
        return std::unexpected(error);
    };
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&actions, descriptors[1], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&actions, descriptors[1], STDERR_FILENO);
    posix_spawn_file_actions_addclose(&actions, descriptors[0]);
    posix_spawn_file_actions_addclose(&actions, descriptors[1]);
    if (!options.workingDirectory.empty() &&
        posix_spawn_file_actions_addchdir_np(&actions, options.workingDirectory.c_str()) != 0)
        return fail(Error::Spawn);
    std::vector<std::string> environment;
    std::vector<char*> environmentPointers;
    char* const* environmentPointer = environ;
    if (!options.environment.empty()) {
        environment = mergedEnvironment(options.environment);
        environmentPointers = toEnvp(environment);
        environmentPointer = environmentPointers.data();
    }
    pid_t pid = 0;
    const int spawnResult =
        spawnChild(pid, args, &actions, options.ownProcessGroup, environmentPointer);
    posix_spawn_file_actions_destroy(&actions);
    close(descriptors[1]);
    if (spawnResult != 0) {
        close(descriptors[0]);
        return std::unexpected(Error::Spawn);
    }
    const auto started = std::chrono::steady_clock::now();
    auto read =
        readAll(descriptors[0], pid, timeout, options.ownProcessGroup, options.maxOutputBytes);
    close(descriptors[0]);
    if (!read)
        return std::unexpected(read.error());
    int status = 0;
    if (timeout.count() > 0) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started);
        auto remaining = timeout - elapsed;
        remaining = std::max(remaining, std::chrono::milliseconds{1});
        status = waitForChild(pid, remaining, options.ownProcessGroup);
        if (status < 0)
            return std::unexpected(Error::Timeout);
    } else {
        while (waitpid(pid, &status, 0) == -1) {
            if (errno != EINTR)
                return std::unexpected(Error::Spawn);
        }
        status = exitStatusOf(status);
    }
    CommandOutput output;
    output.text = std::move(read->text);
    output.status = status;
    output.truncated = read->truncated;
    return output;
}

std::expected<CommandOutput, Error> runCaptured(std::span<const std::string> args,
                                                std::chrono::milliseconds timeout) {
    SpawnOptions options;
    options.ownProcessGroup = true;
    return runCaptured(args, timeout, options);
}

std::expected<CommandOutput, Error> runCaptured(std::span<const std::string> args) {
    return runCaptured(args, DEFAULT_TIMEOUT);
}

bool commandExists(std::string_view name) {
    const char* path = std::getenv("PATH");
    if (path == nullptr)
        return false;
    std::string_view remaining{path};
    while (!remaining.empty()) {
        const auto separator = remaining.find(':');
        const auto directory = remaining.substr(0, separator);
        const auto candidate = std::filesystem::path{directory} / name;
        std::error_code error;
        if (std::filesystem::exists(candidate, error) && ::access(candidate.c_str(), X_OK) == 0)
            return true;
        if (separator == std::string_view::npos)
            break;
        remaining.remove_prefix(separator + 1);
    }
    return false;
}

}
