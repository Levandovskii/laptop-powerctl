#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>
#include <vector>

#include "niri-powerctl/session.hpp"

namespace {

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        path = std::filesystem::temp_directory_path() / "niri-powerctl-session-test";
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }

    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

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
