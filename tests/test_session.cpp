#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

#include "powerctl/session.hpp"

namespace {

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        path = std::filesystem::temp_directory_path() / "powerctl-session-test";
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
    REQUIRE(powerctl::sessionContent(true) ==
            "debug {\n"
            "    ignore-drm-device \"/dev/dri/card1\"\n"
            "    ignore-drm-device \"/dev/dri/renderD129\"\n"
            "}\n");
    REQUIRE(powerctl::sessionContent(false).empty());
}

TEST_CASE("session write round trip") {
    TempDir directory;
    const auto include = directory.path / "power-mode.kdl";
    REQUIRE(powerctl::sessionWrite(include, true).has_value());
    REQUIRE(powerctl::sessionIsEco(include));
    REQUIRE(powerctl::sessionWrite(include, false).has_value());
    REQUIRE_FALSE(powerctl::sessionIsEco(include));
}

TEST_CASE("session detection on fixtures") {
    REQUIRE(powerctl::sessionIsEco("tests/fixtures/niri_eco.kdl"));
    REQUIRE_FALSE(powerctl::sessionIsEco("tests/fixtures/niri_normal.kdl"));
    REQUIRE_FALSE(powerctl::sessionIsEco("tests/fixtures/missing.kdl"));
}
