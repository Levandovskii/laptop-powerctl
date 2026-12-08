#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "niri-powerctl/completion.hpp"
#include "niri-powerctl/exec.hpp"
#include "niri-powerctl/version.hpp"

#ifndef NIRI_POWERCTL_MAN_PAGE
#define NIRI_POWERCTL_MAN_PAGE "man/niri-powerctl.1"
#endif

namespace {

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

TEST_CASE("watch status reports the daemon state") {
    REQUIRE(runCli({"watch", "status"}) == 0);
}

TEST_CASE("status does not leak daemon internals") {
    const std::array<std::string, 2> command{NIRI_POWERCTL_BINARY, "status"};
    const auto output = niri_powerctl::runCaptured(command);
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
    const std::array<std::string, 3> command{NIRI_POWERCTL_BINARY, "help", "policy"};
    const auto output = niri_powerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->text.find("whole set of settings") != std::string::npos);
    REQUIRE(output->text.find("PPD profile") != std::string::npos);
    REQUIRE(output->text.find("examples:") != std::string::npos);
}

TEST_CASE("typo suggests the nearest command") {
    const std::array<std::string, 2> command{NIRI_POWERCTL_BINARY, "stauts"};
    const auto output = niri_powerctl::runCaptured(command);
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
    std::ifstream man{NIRI_POWERCTL_MAN_PAGE};
    std::string firstLine;
    REQUIRE(std::getline(man, firstLine));
    REQUIRE(firstLine.find(NIRI_POWERCTL_VERSION) != std::string::npos);
}

TEST_CASE("color flag removes escapes when never") {
    const std::array<std::string, 3> command{NIRI_POWERCTL_BINARY, "--color=never", "status"};
    const auto output = niri_powerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->text.find("\x1b[") == std::string::npos);
}

TEST_CASE("color flag adds escapes when always") {
    const std::array<std::string, 3> command{NIRI_POWERCTL_BINARY, "--color=always", "status"};
    const auto output = niri_powerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->text.find("\x1b[") != std::string::npos);
}

TEST_CASE("apply is not a command anymore") {
    REQUIRE(runCli({"apply"}) == 2);
}

TEST_CASE("session is not a command anymore") {
    REQUIRE(runCli({"session"}) == 2);
    const std::array<std::string, 2> help{NIRI_POWERCTL_BINARY, "help"};
    const auto helpOutput = niri_powerctl::runCaptured(help);
    REQUIRE(helpOutput.has_value());
    REQUIRE(helpOutput->status == 0);
    REQUIRE(helpOutput->text.find("session") == std::string::npos);
    for (const auto* shell : {"bash", "zsh", "fish"}) {
        const auto script = niri_powerctl::completion(shell);
        REQUIRE(script.has_value());
        REQUIRE(script->find("session") == std::string::npos);
    }
}

TEST_CASE("display is not a command anymore") {
    REQUIRE(runCli({"display"}) == 2);
    const std::array<std::string, 2> help{NIRI_POWERCTL_BINARY, "help"};
    const auto helpOutput = niri_powerctl::runCaptured(help);
    REQUIRE(helpOutput.has_value());
    REQUIRE(helpOutput->status == 0);
    REQUIRE(helpOutput->text.find("display") == std::string::npos);
    for (const auto* shell : {"bash", "zsh", "fish"}) {
        const auto script = niri_powerctl::completion(shell);
        REQUIRE(script.has_value());
        REQUIRE(script->find("display") == std::string::npos);
        REQUIRE(script->find("HOOK_") == std::string::npos);
    }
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
    REQUIRE(runCli({"completion", "fish"}) == 0);
    REQUIRE(runCli({"completion", "tcsh"}) == 2);
}

TEST_CASE("completion lists every command") {
    const auto zsh = niri_powerctl::completion("zsh");
    REQUIRE(zsh.has_value());
    for (const auto* name :
         {"status", "policy", "gpu", "watch", "config", "version", "completion", "help"})
        REQUIRE(zsh->find(name) != std::string::npos);
    REQUIRE(zsh->find("display") == std::string::npos);
    REQUIRE(zsh->find("validate") != std::string::npos);
    REQUIRE(zsh->find("_arguments") != std::string::npos);
    REQUIRE(zsh->find("apply") != std::string::npos);
    REQUIRE(zsh->find("fish") != std::string::npos);
    const auto bash = niri_powerctl::completion("bash");
    REQUIRE(bash.has_value());
    REQUIRE(bash->find("niri-powerctl") != std::string::npos);
    REQUIRE(bash->find("npctl") != std::string::npos);
    REQUIRE(bash->find("complete -F _niri_powerctl niri-powerctl npctl") != std::string::npos);
    const auto fish = niri_powerctl::completion("fish");
    REQUIRE(fish.has_value());
    REQUIRE(fish->find("complete -c $cmd") != std::string::npos);
    REQUIRE(fish->find("for cmd in niri-powerctl npctl") != std::string::npos);
    REQUIRE(fish->find("-l source") != std::string::npos);
    REQUIRE(fish->find("__fish_complete_command") != std::string::npos);
    REQUIRE_FALSE(niri_powerctl::completion("tcsh").has_value());
}
