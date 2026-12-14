#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "laptop-powerctl/completion.hpp"
#include "laptop-powerctl/exec.hpp"
#include "laptop-powerctl/version.hpp"

#ifndef LAPTOP_POWERCTL_MAN_PAGE
#define LAPTOP_POWERCTL_MAN_PAGE "man/laptop-powerctl.1"
#endif

namespace {

int runCli(std::vector<std::string> arguments) {
    std::vector<std::string> command{LAPTOP_POWERCTL_BINARY};
    command.insert(command.end(), arguments.begin(), arguments.end());
    setenv("LAPTOP_POWERCTL_SYSTEM_CONFIG", "/nonexistent/laptop-powerctl.conf", 1);
    setenv("XDG_CONFIG_HOME", "/nonexistent/laptop-powerctl-test-config", 1);
    const auto status = laptop_powerctl::runCommandStatus(command);
    if (!status)
        return -1;
    return *status;
}

}

TEST_CASE("watch status reports the daemon state") {
    REQUIRE(runCli({"watch", "status"}) == 0);
}

TEST_CASE("status does not leak daemon internals") {
    const std::array<std::string, 2> command{LAPTOP_POWERCTL_BINARY, "status"};
    const auto output = laptop_powerctl::runCaptured(command);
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
    const std::array<std::string, 3> command{LAPTOP_POWERCTL_BINARY, "help", "policy"};
    const auto output = laptop_powerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->text.find("whole set of settings") != std::string::npos);
    REQUIRE(output->text.find("PPD profile") != std::string::npos);
    REQUIRE(output->text.find("examples:") != std::string::npos);
}

TEST_CASE("typo suggests the nearest command") {
    const std::array<std::string, 2> command{LAPTOP_POWERCTL_BINARY, "stauts"};
    const auto output = laptop_powerctl::runCaptured(command);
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
    std::ifstream man{LAPTOP_POWERCTL_MAN_PAGE};
    std::string firstLine;
    REQUIRE(std::getline(man, firstLine));
    REQUIRE(firstLine.find(LAPTOP_POWERCTL_VERSION) != std::string::npos);
}

TEST_CASE("help and man use one gpu bracket style") {
    const std::array<std::string, 2> command{LAPTOP_POWERCTL_BINARY, "help"};
    const auto output = laptop_powerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("gpu pin on|off") != std::string::npos);
    REQUIRE(output->text.find("<on|off>") == std::string::npos);
    REQUIRE(output->text.find("-v, --verbose") != std::string::npos);
    REQUIRE(output->text.find("-q, --quiet") != std::string::npos);

    std::ifstream man{LAPTOP_POWERCTL_MAN_PAGE};
    const std::string text{std::istreambuf_iterator<char>{man}, std::istreambuf_iterator<char>{}};
    REQUIRE(text.find("gpu on|off") != std::string::npos);
    REQUIRE(text.find("gpu load|unload") != std::string::npos);
    REQUIRE(text.find("gpu pin on|off") != std::string::npos);
    REQUIRE(text.find("gpu pin on | off") == std::string::npos);
    REQUIRE(text.find("\\-q") != std::string::npos);
}

TEST_CASE("color flag removes escapes when never") {
    const std::array<std::string, 3> command{LAPTOP_POWERCTL_BINARY, "--color=never", "status"};
    const auto output = laptop_powerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->text.find("\x1b[") == std::string::npos);
}

TEST_CASE("color flag adds escapes when always") {
    const std::array<std::string, 3> command{LAPTOP_POWERCTL_BINARY, "--color=always", "status"};
    const auto output = laptop_powerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->text.find("\x1b[") != std::string::npos);
}

TEST_CASE("apply is not a command anymore") {
    REQUIRE(runCli({"apply"}) == 2);
}

TEST_CASE("session is not a command anymore") {
    REQUIRE(runCli({"session"}) == 2);
    const std::array<std::string, 2> help{LAPTOP_POWERCTL_BINARY, "help"};
    const auto helpOutput = laptop_powerctl::runCaptured(help);
    REQUIRE(helpOutput.has_value());
    REQUIRE(helpOutput->status == 0);
    REQUIRE(helpOutput->text.find("session") == std::string::npos);
    for (const auto* shell : {"bash", "zsh", "fish"}) {
        const auto script = laptop_powerctl::completion(shell);
        REQUIRE(script.has_value());
        REQUIRE(script->find("session") == std::string::npos);
    }
}

TEST_CASE("display is not a command anymore") {
    REQUIRE(runCli({"display"}) == 2);
    const std::array<std::string, 2> help{LAPTOP_POWERCTL_BINARY, "help"};
    const auto helpOutput = laptop_powerctl::runCaptured(help);
    REQUIRE(helpOutput.has_value());
    REQUIRE(helpOutput->status == 0);
    REQUIRE(helpOutput->text.find("display") == std::string::npos);
    for (const auto* shell : {"bash", "zsh", "fish"}) {
        const auto script = laptop_powerctl::completion(shell);
        REQUIRE(script.has_value());
        REQUIRE(script->find("display") == std::string::npos);
        REQUIRE(script->find("HOOK_") == std::string::npos);
    }
}

TEST_CASE("help keeps the backlight policy without a brightness command") {
    const std::array<std::string, 3> policy{LAPTOP_POWERCTL_BINARY, "help", "policy"};
    const auto output = laptop_powerctl::runCaptured(policy);
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("AC_BRIGHTNESS") != std::string::npos);
    REQUIRE(output->text.find("BATTERY_BRIGHTNESS") != std::string::npos);
    REQUIRE(output->text.find("BACKLIGHT") != std::string::npos);

    const std::array<std::string, 2> usage{LAPTOP_POWERCTL_BINARY, "help"};
    const auto usageOutput = laptop_powerctl::runCaptured(usage);
    REQUIRE(usageOutput.has_value());
    REQUIRE(usageOutput->status == 0);
    REQUIRE(usageOutput->text.find("brightness") == std::string::npos);
    for (const auto* shell : {"bash", "zsh", "fish"}) {
        const auto script = laptop_powerctl::completion(shell);
        REQUIRE(script.has_value());
        REQUIRE(script->find("brightness") == std::string::npos);
    }
}

TEST_CASE("help and completions describe battery care") {
    const std::array<std::string, 3> command{LAPTOP_POWERCTL_BINARY, "help", "charge"};
    const auto output = laptop_powerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("CONSERVATION_MODE") != std::string::npos);
    REQUIRE(output->text.find("<percent|on|off>") != std::string::npos);

    const std::array<std::string, 2> usage{LAPTOP_POWERCTL_BINARY, "help"};
    const auto usageOutput = laptop_powerctl::runCaptured(usage);
    REQUIRE(usageOutput.has_value());
    REQUIRE(usageOutput->status == 0);
    REQUIRE(usageOutput->text.find("charge set <percent|on|off>") != std::string::npos);

    for (const auto* shell : {"bash", "zsh", "fish"}) {
        const auto script = laptop_powerctl::completion(shell);
        REQUIRE(script.has_value());
        REQUIRE(script->find("on off") != std::string::npos);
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
    const auto zsh = laptop_powerctl::completion("zsh");
    REQUIRE(zsh.has_value());
    for (const auto* name : {"status",
                             "policy",
                             "gpu",
                             "charge",
                             "hook",
                             "watch",
                             "config",
                             "version",
                             "completion",
                             "help"})
        REQUIRE(zsh->find(name) != std::string::npos);
    REQUIRE(zsh->find("hook command") != std::string::npos);
    REQUIRE(zsh->find("hook event") != std::string::npos);
    REQUIRE(zsh->find("display") == std::string::npos);
    REQUIRE(zsh->find("validate") != std::string::npos);
    REQUIRE(zsh->find("_arguments") != std::string::npos);
    REQUIRE(zsh->find("apply") != std::string::npos);
    REQUIRE(zsh->find("fish") != std::string::npos);
    REQUIRE(zsh->find("load") != std::string::npos);
    REQUIRE(zsh->find("unload") != std::string::npos);
    REQUIRE(zsh->find(" on ") != std::string::npos);
    REQUIRE(zsh->find(" off ") != std::string::npos);
    const auto bash = laptop_powerctl::completion("bash");
    REQUIRE(bash.has_value());
    REQUIRE(bash->find("laptop-powerctl") != std::string::npos);
    REQUIRE(bash->find("lpctl") != std::string::npos);
    REQUIRE(bash->find("complete -F _laptop_powerctl laptop-powerctl lpctl") != std::string::npos);
    REQUIRE(bash->find("load") != std::string::npos);
    REQUIRE(bash->find("unload") != std::string::npos);
    const auto fish = laptop_powerctl::completion("fish");
    REQUIRE(fish.has_value());
    REQUIRE(fish->find("load unload") != std::string::npos);
    REQUIRE(fish->find("complete -c $cmd") != std::string::npos);
    REQUIRE(fish->find("for cmd in laptop-powerctl lpctl") != std::string::npos);
    REQUIRE(fish->find("-l source") != std::string::npos);
    REQUIRE(fish->find("__fish_complete_command") != std::string::npos);
    REQUIRE_FALSE(laptop_powerctl::completion("tcsh").has_value());
}
