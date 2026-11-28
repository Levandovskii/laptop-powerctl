#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

#include "npowerctl/session.hpp"

namespace {

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        path = std::filesystem::temp_directory_path() / "npowerctl-session-test";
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
    REQUIRE(npowerctl::sessionContent(true) == "debug {\n"
                                               "    ignore-drm-device \"/dev/dri/card1\"\n"
                                               "    ignore-drm-device \"/dev/dri/renderD129\"\n"
                                               "}\n");
    REQUIRE(npowerctl::sessionContent(false).empty());
}

TEST_CASE("session write round trip") {
    TempDir directory;
    const auto include = directory.path / "power-mode.kdl";
    REQUIRE(npowerctl::sessionWrite(include, true).has_value());
    REQUIRE(npowerctl::sessionIsEco(include));
    REQUIRE(npowerctl::sessionWrite(include, false).has_value());
    REQUIRE_FALSE(npowerctl::sessionIsEco(include));
}

TEST_CASE("session detection on fixtures") {
    REQUIRE(npowerctl::sessionIsEco("tests/fixtures/niri_eco.kdl"));
    REQUIRE_FALSE(npowerctl::sessionIsEco("tests/fixtures/niri_normal.kdl"));
    REQUIRE_FALSE(npowerctl::sessionIsEco("tests/fixtures/missing.kdl"));
}
