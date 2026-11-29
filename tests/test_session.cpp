#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>
#include <vector>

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
    const std::vector<std::string> nodes{"/dev/dri/card1", "/dev/dri/renderD129"};
    REQUIRE(npowerctl::sessionContent(true, nodes) ==
            "debug {\n"
            "    ignore-drm-device \"/dev/dri/card1\"\n"
            "    ignore-drm-device \"/dev/dri/renderD129\"\n"
            "}\n");
    REQUIRE(npowerctl::sessionContent(false, nodes).empty());
    REQUIRE(npowerctl::sessionContent(true, {}) == "debug {\n}\n");
}

TEST_CASE("session write round trip") {
    TempDir directory;
    const auto include = directory.path / "power-mode.kdl";
    const std::vector<std::string> nodes{"/dev/dri/card1"};
    REQUIRE(npowerctl::sessionWrite(include, true, nodes).has_value());
    REQUIRE(npowerctl::sessionIsEco(include));
    REQUIRE(npowerctl::sessionWrite(include, false, nodes).has_value());
    REQUIRE_FALSE(npowerctl::sessionIsEco(include));
}

TEST_CASE("session detection on fixtures") {
    REQUIRE(npowerctl::sessionIsEco("tests/fixtures/niri_eco.kdl"));
    REQUIRE_FALSE(npowerctl::sessionIsEco("tests/fixtures/niri_normal.kdl"));
    REQUIRE_FALSE(npowerctl::sessionIsEco("tests/fixtures/missing.kdl"));
}
