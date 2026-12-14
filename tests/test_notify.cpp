#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

#include "laptop-powerctl/notify.hpp"

namespace {

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        const std::string pattern{
            (std::filesystem::temp_directory_path() / "laptop-powerctl-notify-XXXXXX").string()};
        std::vector<char> buffer{pattern.begin(), pattern.end()};
        buffer.push_back('\0');
        if (::mkdtemp(buffer.data()) == nullptr)
            throw std::runtime_error{"mkdtemp failed"};
        path = std::filesystem::path{buffer.data()};
    }

    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

struct PathGuard {
    bool hadValue{false};
    std::string saved;

    explicit PathGuard(const std::filesystem::path& value) {
        if (const char* current = std::getenv("PATH"); current != nullptr) {
            hadValue = true;
            saved = current;
        }
        setenv("PATH", value.c_str(), 1);
    }

    ~PathGuard() {
        if (hadValue)
            setenv("PATH", saved.c_str(), 1);
        else
            unsetenv("PATH");
    }

    PathGuard(const PathGuard&) = delete;
    PathGuard& operator=(const PathGuard&) = delete;
};

struct EnvGuard {
    std::string name;
    bool hadValue{false};
    std::string saved;

    EnvGuard(std::string variable, std::string value) : name{std::move(variable)} {
        if (const char* current = std::getenv(name.c_str()); current != nullptr) {
            hadValue = true;
            saved = current;
        }
        setenv(name.c_str(), value.c_str(), 1);
    }

    explicit EnvGuard(std::string variable) : name{std::move(variable)} {
        if (const char* current = std::getenv(name.c_str()); current != nullptr) {
            hadValue = true;
            saved = current;
        }
        unsetenv(name.c_str());
    }

    ~EnvGuard() {
        if (hadValue)
            setenv(name.c_str(), saved.c_str(), 1);
        else
            unsetenv(name.c_str());
    }

    EnvGuard(const EnvGuard&) = delete;
    EnvGuard& operator=(const EnvGuard&) = delete;
};

void writeScript(const std::filesystem::path& path, const std::string& body) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file{path};
    file << "#!/bin/sh\n" << body;
    file.close();
    ::chmod(path.c_str(), 0755);
}

std::string readFile(const std::filesystem::path& path) {
    std::ifstream file{path};
    return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

std::string captureStderr(const std::function<void()>& action) {
    const auto path = std::filesystem::temp_directory_path() /
                      ("laptop-powerctl-notify-" + std::to_string(::getpid()) + ".err");
    std::fflush(stderr);
    const int saved = ::dup(STDERR_FILENO);
    const int descriptor = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (descriptor >= 0) {
        ::dup2(descriptor, STDERR_FILENO);
        ::close(descriptor);
    }
    action();
    std::fflush(stderr);
    if (saved >= 0) {
        ::dup2(saved, STDERR_FILENO);
        ::close(saved);
    }
    const std::string text = readFile(path);
    std::error_code error;
    std::filesystem::remove(path, error);
    REQUIRE(descriptor >= 0);
    return text;
}

}

TEST_CASE("notification availability needs a user session bus") {
    REQUIRE_FALSE(laptop_powerctl::notifyAvailable(0, "/run/user/1000/bus"));
    REQUIRE_FALSE(laptop_powerctl::notifyAvailable(1000, nullptr));
    REQUIRE_FALSE(laptop_powerctl::notifyAvailable(1000, ""));
    REQUIRE(laptop_powerctl::notifyAvailable(1000, "unix:path=/run/user/1000/bus"));
}

TEST_CASE("notification is skipped silently without a session bus") {
    const TempDir dir;
    const PathGuard path{dir.path};
    const EnvGuard bus{"DBUS_SESSION_BUS_ADDRESS"};
    const std::string text = captureStderr([] {
        const auto result = laptop_powerctl::notifySend("Power: AC", "profile=balanced");
        REQUIRE_FALSE(result.has_value());
        REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
    });
    REQUIRE(text.empty());
}

TEST_CASE("notification passes the summary and body to notify-send") {
    if (::geteuid() == 0)
        SKIP("notifications are unavailable to root");
    const TempDir dir;
    const auto log = dir.path / "notify.log";
    writeScript(dir.path / "bin" / "notify-send",
                "printf '%s\\n' \"$*\" >> \"$NOTIFY_LOG\"\nexit 0\n");
    const PathGuard path{dir.path / "bin"};
    const EnvGuard bus{"DBUS_SESSION_BUS_ADDRESS", "unix:path=/tmp/test-bus"};
    setenv("NOTIFY_LOG", log.c_str(), 1);

    REQUIRE(laptop_powerctl::notifySend("Power: AC", "profile=balanced mode=1920x1080@144.000")
                .has_value());
    REQUIRE(readFile(log) == "Power: AC profile=balanced mode=1920x1080@144.000\n");
    unsetenv("NOTIFY_LOG");
}

TEST_CASE("notification reports a failing notify-send") {
    if (::geteuid() == 0)
        SKIP("notifications are unavailable to root");
    const TempDir dir;
    writeScript(dir.path / "bin" / "notify-send", "exit 1\n");
    const PathGuard path{dir.path / "bin"};
    const EnvGuard bus{"DBUS_SESSION_BUS_ADDRESS", "unix:path=/tmp/test-bus"};

    const auto result = laptop_powerctl::notifySend("Power: battery", "profile=power-saver");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Spawn);
}

TEST_CASE("notification is unavailable without notify-send") {
    if (::geteuid() == 0)
        SKIP("notifications are unavailable to root");
    const TempDir dir;
    const PathGuard path{dir.path};
    const EnvGuard bus{"DBUS_SESSION_BUS_ADDRESS", "unix:path=/tmp/test-bus"};
    const auto result = laptop_powerctl::notifySend("Power: AC", "profile=balanced");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::NotFound);
}
