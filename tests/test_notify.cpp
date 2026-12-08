#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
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

}

TEST_CASE("notification passes the summary and body to notify-send") {
    const TempDir dir;
    const auto log = dir.path / "notify.log";
    writeScript(dir.path / "bin" / "notify-send",
                "printf '%s\\n' \"$*\" >> \"$NOTIFY_LOG\"\nexit 0\n");
    const PathGuard path{dir.path / "bin"};
    setenv("NOTIFY_LOG", log.c_str(), 1);

    REQUIRE(laptop_powerctl::notifySend("Power: AC", "profile=balanced mode=1920x1080@144.000")
                .has_value());
    REQUIRE(readFile(log) == "Power: AC profile=balanced mode=1920x1080@144.000\n");
    unsetenv("NOTIFY_LOG");
}

TEST_CASE("notification reports a failing notify-send") {
    const TempDir dir;
    writeScript(dir.path / "bin" / "notify-send", "exit 1\n");
    const PathGuard path{dir.path / "bin"};

    const auto result = laptop_powerctl::notifySend("Power: battery", "profile=power-saver");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Spawn);
}

TEST_CASE("notification is unavailable without notify-send") {
    const TempDir dir;
    const PathGuard path{dir.path};
    const auto result = laptop_powerctl::notifySend("Power: AC", "profile=balanced");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::NotFound);
}
