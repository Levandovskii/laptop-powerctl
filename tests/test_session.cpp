#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "niri-powerctl/exec.hpp"
#include "niri-powerctl/session.hpp"

namespace {

std::filesystem::path uniqueTempDir(const std::string& prefix) {
    const auto pattern = (std::filesystem::temp_directory_path() / (prefix + "-XXXXXX")).string();
    std::vector<char> buffer(pattern.begin(), pattern.end());
    buffer.push_back('\0');
    const char* created = ::mkdtemp(buffer.data());
    if (created == nullptr)
        return {};
    return std::filesystem::path{created};
}

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        path = uniqueTempDir("niri-powerctl-session-test");
        std::filesystem::create_directories(path);
    }

    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

struct RuntimeDirGuard {
    bool hadValue{false};
    std::string saved;

    explicit RuntimeDirGuard(const std::filesystem::path& replacement) {
        if (const char* current = std::getenv("XDG_RUNTIME_DIR"); current != nullptr) {
            hadValue = true;
            saved = current;
        }
        setenv("XDG_RUNTIME_DIR", replacement.c_str(), 1);
    }

    ~RuntimeDirGuard() {
        if (hadValue)
            setenv("XDG_RUNTIME_DIR", saved.c_str(), 1);
        else
            unsetenv("XDG_RUNTIME_DIR");
    }
};

int runCli(std::vector<std::string> arguments) {
    std::vector<std::string> command{NIRI_POWERCTL_BINARY};
    command.insert(command.end(), arguments.begin(), arguments.end());
    setenv("NIRI_POWERCTL_SYSTEM_CONFIG", "/nonexistent/niri-powerctl.conf", 1);
    setenv("XDG_CONFIG_HOME", "/nonexistent/niri-powerctl-test-config", 1);
    const auto status = niri_powerctl::runCommandStatus(command);
    if (!status)
        return -1;
    return *status;
}

}

TEST_CASE("eco include content") {
    const std::vector<std::string> nodes{"/dev/dri/card1", "/dev/dri/renderD129"};
    REQUIRE(niri_powerctl::sessionContent(true, nodes) ==
            "// managed by niri-powerctl: eco\n"
            "debug {\n"
            "    ignore-drm-device \"/dev/dri/card1\"\n"
            "    ignore-drm-device \"/dev/dri/renderD129\"\n"
            "}\n");
    REQUIRE(niri_powerctl::sessionContent(false, nodes).empty());
    REQUIRE(niri_powerctl::sessionContent(true, {}) ==
            "// managed by niri-powerctl: eco\ndebug {\n}\n");
}

TEST_CASE("session write round trip") {
    TempDir directory;
    const auto include = directory.path / "power-mode.kdl";
    const std::vector<std::string> nodes{"/dev/dri/card1"};
    REQUIRE(niri_powerctl::sessionWrite(include, true, nodes).has_value());
    REQUIRE(niri_powerctl::sessionIsEco(include));
    REQUIRE(niri_powerctl::sessionWrite(include, false, nodes).has_value());
    REQUIRE_FALSE(niri_powerctl::sessionIsEco(include));
}

TEST_CASE("eco session without nodes is still eco") {
    TempDir directory;
    const auto include = directory.path / "power-mode.kdl";
    REQUIRE(niri_powerctl::sessionWrite(include, true, {}).has_value());
    REQUIRE(niri_powerctl::sessionIsEco(include));
}

TEST_CASE("session detection on fixtures") {
    REQUIRE(niri_powerctl::sessionIsEco("tests/fixtures/niri_eco.kdl"));
    REQUIRE_FALSE(niri_powerctl::sessionIsEco("tests/fixtures/niri_normal.kdl"));
    REQUIRE_FALSE(niri_powerctl::sessionIsEco("tests/fixtures/missing.kdl"));
}

TEST_CASE("session write replaces the target atomically") {
    TempDir directory;
    const auto include = directory.path / "power-mode.kdl";
    {
        std::ofstream file{include};
        file << "old content\n";
    }
    const std::vector<std::string> nodes{"/dev/dri/card1"};
    REQUIRE(niri_powerctl::sessionWrite(include, true, nodes).has_value());

    std::ifstream file{include};
    const std::string content{std::istreambuf_iterator<char>{file},
                              std::istreambuf_iterator<char>{}};
    REQUIRE(content == niri_powerctl::sessionContent(true, nodes));

    std::size_t entries{0};
    for (const auto& entry : std::filesystem::directory_iterator{directory.path}) {
        ++entries;
        REQUIRE(entry.path().filename() == include.filename());
    }
    REQUIRE(entries == 1);

    const auto permissions = std::filesystem::status(include).permissions();
    REQUIRE((permissions & std::filesystem::perms::group_all) == std::filesystem::perms::none);
    REQUIRE((permissions & std::filesystem::perms::others_all) == std::filesystem::perms::none);
}

TEST_CASE("gpu pin rejects a dry run and writes no pin") {
    TempDir directory;
    const RuntimeDirGuard guard{directory.path};
    REQUIRE(runCli({"gpu", "pin", "on", "--dry-run"}) == 2);
    REQUIRE_FALSE(std::filesystem::exists(directory.path / "niri-powerctl-gpu.pin"));
}
