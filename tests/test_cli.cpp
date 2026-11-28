#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "npowerctl/completion.hpp"
#include "npowerctl/exec.hpp"
#include "npowerctl/version.hpp"

namespace {

int runCli(std::vector<std::string> arguments) {
    std::vector<std::string> command{NPOWERCTL_BINARY};
    command.insert(command.end(), arguments.begin(), arguments.end());
    setenv("NPOWERCTL_SYSTEM_CONFIG", "/nonexistent/niri-powerctl.conf", 1);
    setenv("XDG_CONFIG_HOME", "/nonexistent/npowerctl-test-config", 1);
    const auto status = npowerctl::runCommandStatus(command);
    if (!status)
        return -1;
    return *status;
}

}

TEST_CASE("watch status reports the daemon state") {
    REQUIRE(runCli({"watch", "status"}) == 0);
}

TEST_CASE("status does not leak daemon internals") {
    const std::array<std::string, 2> command{NPOWERCTL_BINARY, "status"};
    const auto output = npowerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->text.find("watch") == std::string::npos);
}

TEST_CASE("unknown command exits 2") {
    REQUIRE(runCli({"stauts"}) == 2);
}

TEST_CASE("subcommand help exits 0") {
    REQUIRE(runCli({"gpu", "--help"}) == 0);
    REQUIRE(runCli({"policy", "-h"}) == 0);
}

TEST_CASE("policy help explains the concept") {
    const std::array<std::string, 3> command{NPOWERCTL_BINARY, "help", "policy"};
    const auto output = npowerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->text.find("whole set of settings") != std::string::npos);
    REQUIRE(output->text.find("PPD profile") != std::string::npos);
    REQUIRE(output->text.find("examples:") != std::string::npos);
}

TEST_CASE("typo suggests the nearest command") {
    const std::array<std::string, 2> command{NPOWERCTL_BINARY, "stauts"};
    const auto output = npowerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->text.find("Did you mean \"status\"") != std::string::npos);
}

TEST_CASE("help for a known command exits 0") {
    REQUIRE(runCli({"help", "gpu"}) == 0);
}

TEST_CASE("help for an unknown command exits 2") {
    REQUIRE(runCli({"help", "nope"}) == 2);
}

TEST_CASE("version exits 0") {
    REQUIRE(runCli({"version"}) == 0);
}

TEST_CASE("version matches the man page") {
    std::ifstream man{"man/npowerctl.1"};
    std::string firstLine;
    REQUIRE(std::getline(man, firstLine));
    REQUIRE(firstLine.find(NPOWERCTL_VERSION) != std::string::npos);
}

TEST_CASE("color flag removes escapes when never") {
    const std::array<std::string, 3> command{NPOWERCTL_BINARY, "--color=never", "status"};
    const auto output = npowerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->text.find("\x1b[") == std::string::npos);
}

TEST_CASE("color flag adds escapes when always") {
    const std::array<std::string, 3> command{NPOWERCTL_BINARY, "--color=always", "status"};
    const auto output = npowerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->text.find("\x1b[") != std::string::npos);
}

TEST_CASE("apply is not a command anymore") {
    REQUIRE(runCli({"apply"}) == 2);
}

TEST_CASE("config path exits 0") {
    REQUIRE(runCli({"config", "path"}) == 0);
}

TEST_CASE("config show exits 0") {
    REQUIRE(runCli({"config", "show"}) == 0);
}

TEST_CASE("config validate accepts a known config") {
    REQUIRE(runCli({"--config", "tests/fixtures/system.conf", "config", "validate"}) == 0);
}

TEST_CASE("config validate rejects unknown keys") {
    REQUIRE(runCli({"--config", "tests/fixtures/bad.conf", "config", "validate"}) == 2);
}

TEST_CASE("config validate rejects invalid values") {
    REQUIRE(runCli({"--config", "tests/fixtures/bad_value.conf", "config", "validate"}) == 2);
}

TEST_CASE("completion for an unsupported shell exits 2") {
    REQUIRE(runCli({"completion", "fish"}) == 2);
}

TEST_CASE("completion lists every command") {
    const auto zsh = npowerctl::completion("zsh");
    REQUIRE(zsh.has_value());
    for (const auto* name : {"status",
                             "policy",
                             "display",
                             "session",
                             "gpu",
                             "watch",
                             "config",
                             "version",
                             "completion",
                             "help"})
        REQUIRE(zsh->find(name) != std::string::npos);
    REQUIRE(zsh->find("validate") != std::string::npos);
    REQUIRE(zsh->find("eco") != std::string::npos);
    const auto bash = npowerctl::completion("bash");
    REQUIRE(bash.has_value());
    REQUIRE(bash->find("npowerctl") != std::string::npos);
    REQUIRE_FALSE(npowerctl::completion("fish").has_value());
}
