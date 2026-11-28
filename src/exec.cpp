#include "npowerctl/exec.hpp"

#include <array>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <spawn.h>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace npowerctl {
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

int waitForChild(pid_t pid, std::chrono::milliseconds timeout) {
    if (timeout.count() <= 0) {
        int status = 0;
        while (waitpid(pid, &status, 0) == -1) {
            if (errno != EINTR)
                return -1;
        }
        if (WIFEXITED(status) && WEXITSTATUS(status) == 0)
            return 0;
        return -1;
    }
    std::chrono::milliseconds waited{0};
    while (waited < timeout) {
        int status = 0;
        if (waitpid(pid, &status, WNOHANG) == pid) {
            if (WIFEXITED(status) && WEXITSTATUS(status) == 0)
                return 0;
            return -1;
        }
        std::this_thread::sleep_for(POLL_SLICE);
        waited += POLL_SLICE;
    }
    kill(pid, SIGTERM);
    std::chrono::milliseconds grace{0};
    while (grace < TERM_GRACE) {
        if (waitpid(pid, nullptr, WNOHANG) == pid)
            return -1;
        std::this_thread::sleep_for(POLL_SLICE);
        grace += POLL_SLICE;
    }
    kill(pid, SIGKILL);
    waitpid(pid, nullptr, 0);
    return -1;
}

} // namespace

int runCommand(std::span<const std::string> args, std::chrono::milliseconds timeout) {
    if (args.empty())
        return -1;
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    auto argv = toArgv(args);
    pid_t pid = 0;
    const int spawnResult = posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (spawnResult != 0)
        return -1;
    return waitForChild(pid, timeout);
}

int runCommandInherit(std::span<const std::string> args, std::chrono::milliseconds timeout) {
    if (args.empty())
        return -1;
    auto argv = toArgv(args);
    pid_t pid = 0;
    if (posix_spawnp(&pid, argv[0], nullptr, nullptr, argv.data(), environ) != 0)
        return -1;
    return waitForChild(pid, timeout);
}

std::expected<int, Error> runCommandStatus(std::span<const std::string> args) {
    if (args.empty())
        return std::unexpected(Error::Usage);
    auto argv = toArgv(args);
    pid_t pid = 0;
    if (posix_spawnp(&pid, argv[0], nullptr, nullptr, argv.data(), environ) != 0)
        return std::unexpected(Error::Spawn);
    int status = 0;
    while (waitpid(pid, &status, 0) == -1) {
        if (errno != EINTR)
            return std::unexpected(Error::Spawn);
    }
    if (!WIFEXITED(status))
        return 1;
    return WEXITSTATUS(status);
}

std::expected<CommandOutput, Error> runCaptured(std::span<const std::string> args) {
    if (args.empty())
        return std::unexpected(Error::Usage);
    std::array<int, 2> descriptors{};
    if (pipe2(descriptors.data(), O_CLOEXEC) != 0)
        return std::unexpected(Error::Io);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, descriptors[1], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&actions, descriptors[1], STDERR_FILENO);
    posix_spawn_file_actions_addclose(&actions, descriptors[0]);
    posix_spawn_file_actions_addclose(&actions, descriptors[1]);
    auto argv = toArgv(args);
    pid_t pid = 0;
    const int spawnResult = posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(descriptors[1]);
    if (spawnResult != 0) {
        close(descriptors[0]);
        return std::unexpected(Error::Spawn);
    }
    std::string text;
    std::array<char, 4096> buffer{};
    ssize_t length = 0;
    while ((length = read(descriptors[0], buffer.data(), buffer.size())) > 0)
        text.append(buffer.data(), static_cast<std::size_t>(length));
    close(descriptors[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) == -1) {
        if (errno != EINTR)
            return std::unexpected(Error::Spawn);
    }
    CommandOutput output;
    output.text = std::move(text);
    output.status = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
    return output;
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

} // namespace npowerctl
