#include "laptop-powerctl/exec.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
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

int spawnChild(pid_t& pid,
               std::span<const std::string> args,
               posix_spawn_file_actions_t* actions,
               bool ownGroup) {
    auto argv = toArgv(args);
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    if (ownGroup) {
        posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
        posix_spawnattr_setpgroup(&attributes, 0);
    }
    const int result = posix_spawnp(&pid, argv[0], actions, &attributes, argv.data(), environ);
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

int waitForChild(pid_t pid, std::chrono::milliseconds timeout, bool group) {
    if (timeout.count() <= 0) {
        int status = 0;
        while (waitpid(pid, &status, 0) == -1) {
            if (errno != EINTR)
                return -1;
        }
        return exitStatusOf(status);
    }
    std::chrono::milliseconds waited{0};
    while (waited < timeout) {
        int status = 0;
        if (waitpid(pid, &status, WNOHANG) == pid)
            return exitStatusOf(status);
        std::this_thread::sleep_for(POLL_SLICE);
        waited += POLL_SLICE;
    }
    signalChild(pid, SIGTERM, group);
    std::chrono::milliseconds grace{0};
    while (grace < TERM_GRACE) {
        if (waitpid(pid, nullptr, WNOHANG) == pid)
            return -1;
        std::this_thread::sleep_for(POLL_SLICE);
        grace += POLL_SLICE;
    }
    signalChild(pid, SIGKILL, group);
    waitpid(pid, nullptr, 0);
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
                                           std::chrono::milliseconds timeout) {
    if (args.empty())
        return std::unexpected(Error::Usage);
    const bool ownGroup = timeout.count() > 0;
    pid_t pid = 0;
    if (spawnChild(pid, args, nullptr, ownGroup) != 0)
        return std::unexpected(Error::Spawn);
    const int status = waitForChild(pid, timeout, ownGroup);
    if (status < 0)
        return std::unexpected(Error::Spawn);
    return status;
}

void terminateChild(pid_t pid) {
    kill(-pid, SIGTERM);
    std::chrono::milliseconds grace{0};
    while (grace < TERM_GRACE) {
        if (waitpid(pid, nullptr, WNOHANG) == pid)
            return;
        std::this_thread::sleep_for(POLL_SLICE);
        grace += POLL_SLICE;
    }
    kill(-pid, SIGKILL);
    waitpid(pid, nullptr, 0);
}

std::expected<std::string, Error>
readAll(int fileDescriptor, pid_t pid, std::chrono::milliseconds timeout) {
    std::string text;
    std::array<char, 4096> buffer{};
    const bool endless = timeout.count() <= 0;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        int slice{-1};
        if (!endless) {
            const auto remaining = deadline - std::chrono::steady_clock::now();
            if (remaining <= std::chrono::milliseconds::zero()) {
                terminateChild(pid);
                return std::unexpected(Error::Spawn);
            }
            const auto wait = std::min(
                std::chrono::duration_cast<std::chrono::milliseconds>(remaining), POLL_SLICE);
            slice = static_cast<int>(wait.count());
            if (slice <= 0)
                slice = 1;
        }
        pollfd descriptor{};
        descriptor.fd = fileDescriptor;
        descriptor.events = POLLIN;
        const int ready = poll(&descriptor, 1, slice);
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            terminateChild(pid);
            return std::unexpected(Error::Spawn);
        }
        if (ready == 0)
            continue;
        const ssize_t length = read(descriptor.fd, buffer.data(), buffer.size());
        if (length > 0) {
            text.append(buffer.data(), static_cast<std::size_t>(length));
            continue;
        }
        if (length == 0)
            return text;
        if (errno == EINTR || errno == EAGAIN)
            continue;
        terminateChild(pid);
        return std::unexpected(Error::Spawn);
    }
}

std::expected<CommandOutput, Error> runCaptured(std::span<const std::string> args,
                                                std::chrono::milliseconds timeout) {
    if (args.empty())
        return std::unexpected(Error::Usage);
    std::array<int, 2> descriptors{};
    if (pipe2(descriptors.data(), O_CLOEXEC) != 0)
        return std::unexpected(Error::Io);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&actions, descriptors[1], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&actions, descriptors[1], STDERR_FILENO);
    posix_spawn_file_actions_addclose(&actions, descriptors[0]);
    posix_spawn_file_actions_addclose(&actions, descriptors[1]);
    pid_t pid = 0;
    const int spawnResult = spawnChild(pid, args, &actions, true);
    posix_spawn_file_actions_destroy(&actions);
    close(descriptors[1]);
    if (spawnResult != 0) {
        close(descriptors[0]);
        return std::unexpected(Error::Spawn);
    }
    auto text = readAll(descriptors[0], pid, timeout);
    close(descriptors[0]);
    if (!text)
        return std::unexpected(text.error());
    int status = 0;
    while (waitpid(pid, &status, 0) == -1) {
        if (errno != EINTR)
            return std::unexpected(Error::Spawn);
    }
    CommandOutput output;
    output.text = std::move(*text);
    output.status = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
    return output;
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
