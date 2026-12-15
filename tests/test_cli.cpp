#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "laptop-powerctl/completion.hpp"
#include "laptop-powerctl/exec.hpp"
#include "laptop-powerctl/version.hpp"

#ifndef LAPTOP_POWERCTL_MAN_PAGE
#define LAPTOP_POWERCTL_MAN_PAGE "man/laptop-powerctl.1"
#endif

namespace {

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        const std::string pattern{
            (std::filesystem::temp_directory_path() / "laptop-powerctl-cli-XXXXXX").string()};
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

    ~EnvGuard() {
        if (hadValue)
            setenv(name.c_str(), saved.c_str(), 1);
        else
            unsetenv(name.c_str());
    }

    EnvGuard(const EnvGuard&) = delete;
    EnvGuard& operator=(const EnvGuard&) = delete;
};

struct HermeticEnv {
    TempDir runtime;
    TempDir home;
    EnvGuard runtimeDir;
    EnvGuard homeDir;
    EnvGuard systemConfig;
    EnvGuard configHome;
    EnvGuard procRoot;
    EnvGuard devRoot;
    EnvGuard helper;

    HermeticEnv()
        : runtimeDir{"XDG_RUNTIME_DIR", runtime.path.string()}, homeDir{"HOME", home.path.string()},
          systemConfig{"LAPTOP_POWERCTL_SYSTEM_CONFIG", "/nonexistent/laptop-powerctl.conf"},
          configHome{"XDG_CONFIG_HOME", (home.path / "config").string()},
          procRoot{"LAPTOP_POWERCTL_PROC_ROOT", "tests/fixtures/proc_empty"},
          devRoot{"LAPTOP_POWERCTL_DEV_ROOT", "tests/fixtures/dev_empty"},
          helper{"LAPTOP_POWERCTL_HELPER", "/bin/true"} {
    }
};

std::vector<std::string> binaryCommand(std::vector<std::string> arguments) {
    std::vector<std::string> command{LAPTOP_POWERCTL_BINARY, "--root", "tests/fixtures/sys_type"};
    command.insert(command.end(), arguments.begin(), arguments.end());
    return command;
}

int runCli(std::vector<std::string> arguments) {
    const HermeticEnv env;
    const auto status = laptop_powerctl::runCommandStatus(binaryCommand(std::move(arguments)));
    if (!status)
        return -1;
    return *status;
}

auto runCliOutput(std::vector<std::string> arguments) {
    const HermeticEnv env;
    return laptop_powerctl::runCaptured(binaryCommand(std::move(arguments)));
}

}

TEST_CASE("watch status reports the daemon state") {
    REQUIRE(runCli({"watch", "status"}) == 0);
}

TEST_CASE("status does not leak daemon internals") {
    const auto output = runCliOutput({"status"});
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
    const auto output = runCliOutput({"help", "policy"});
    REQUIRE(output.has_value());
    REQUIRE(output->text.find("whole set of settings") != std::string::npos);
    REQUIRE(output->text.find("PPD profile") != std::string::npos);
    REQUIRE(output->text.find("examples:") != std::string::npos);
}

TEST_CASE("typo suggests the nearest command") {
    const auto output = runCliOutput({"stauts"});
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
    const auto output = runCliOutput({"help"});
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
    const auto output = runCliOutput({"--color=never", "status"});
    REQUIRE(output.has_value());
    REQUIRE(output->text.find("\x1b[") == std::string::npos);
}

TEST_CASE("color flag adds escapes when always") {
    const auto output = runCliOutput({"--color=always", "status"});
    REQUIRE(output.has_value());
    REQUIRE(output->text.find("\x1b[") != std::string::npos);
}

TEST_CASE("apply is not a command anymore") {
    REQUIRE(runCli({"apply"}) == 2);
}

TEST_CASE("session is not a command anymore") {
    REQUIRE(runCli({"session"}) == 2);
    const auto helpOutput = runCliOutput({"help"});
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
    const auto helpOutput = runCliOutput({"help"});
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
    const auto output = runCliOutput({"help", "policy"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("AC_BRIGHTNESS") != std::string::npos);
    REQUIRE(output->text.find("BATTERY_BRIGHTNESS") != std::string::npos);
    REQUIRE(output->text.find("BACKLIGHT") != std::string::npos);

    const auto usageOutput = runCliOutput({"help"});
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
    const auto output = runCliOutput({"help", "charge"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("CONSERVATION_MODE") != std::string::npos);
    REQUIRE(output->text.find("<percent|on|off>") != std::string::npos);

    const auto usageOutput = runCliOutput({"help"});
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

TEST_CASE("config validate rejects malformed lines") {
    const TempDir directory;
    const auto path = directory.path / "malformed.conf";
    {
        std::ofstream file{path};
        file << "AC_GPU off\n";
    }
    REQUIRE(runCli({"--config", path.string(), "config", "validate"}) == 2);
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

TEST_CASE("completion scripts advertise the supported options") {
    const auto bash = laptop_powerctl::completion("bash");
    REQUIRE(bash.has_value());
    REQUIRE(bash->find("completion) COMPREPLY=( $(compgen -W \"bash zsh fish\"") !=
            std::string::npos);
    REQUIRE(bash->find("--json --dry-run --source") != std::string::npos);
    REQUIRE(bash->find("watch) COMPREPLY=( $(compgen -W \"status reload --once --json\"") !=
            std::string::npos);
    const auto bashPolicyStart = bash->find("policy)");
    const auto bashGpuStart = bash->find("gpu)");
    REQUIRE(bashPolicyStart != std::string::npos);
    REQUIRE(bashGpuStart != std::string::npos);
    REQUIRE(bashGpuStart > bashPolicyStart);
    const std::string bashPolicy = bash->substr(bashPolicyStart, bashGpuStart - bashPolicyStart);
    const auto bashApplyStart = bashPolicy.find("apply)");
    const auto bashShowStart = bashPolicy.find("show)");
    REQUIRE(bashApplyStart != std::string::npos);
    REQUIRE(bashShowStart != std::string::npos);
    REQUIRE(bashShowStart > bashApplyStart);
    const std::string bashApply = bashPolicy.substr(bashApplyStart, bashShowStart - bashApplyStart);
    const std::string bashShow = bashPolicy.substr(bashShowStart);
    REQUIRE(bashApply.find("--dry-run") != std::string::npos);
    REQUIRE(bashApply.find("--json") != std::string::npos);
    REQUIRE(bashShow.find("--json") != std::string::npos);
    REQUIRE(bashShow.find("--dry-run") == std::string::npos);
    const auto bashChargeStart = bash->find("charge)");
    const auto bashHookStart = bash->find("hook)");
    REQUIRE(bashChargeStart != std::string::npos);
    REQUIRE(bashHookStart != std::string::npos);
    REQUIRE(bashHookStart > bashChargeStart);
    const std::string bashCharge = bash->substr(bashChargeStart, bashHookStart - bashChargeStart);
    const auto bashChargeShowStart = bashCharge.find("show)");
    const auto bashChargeSetStart = bashCharge.find("set)");
    REQUIRE(bashChargeShowStart != std::string::npos);
    REQUIRE(bashChargeSetStart != std::string::npos);
    REQUIRE(bashChargeSetStart > bashChargeShowStart);
    const std::string bashChargeShow =
        bashCharge.substr(bashChargeShowStart, bashChargeSetStart - bashChargeShowStart);
    const std::string bashChargeSet = bashCharge.substr(bashChargeSetStart);
    REQUIRE(bashChargeShow.find("--json") != std::string::npos);
    REQUIRE(bashChargeShow.find("--dry-run") == std::string::npos);
    REQUIRE(bashChargeSet.find("--dry-run") != std::string::npos);
    REQUIRE(bashChargeSet.find("--json") != std::string::npos);

    const auto zsh = laptop_powerctl::completion("zsh");
    REQUIRE(zsh.has_value());
    const auto policyStart = zsh->find("_laptop_powerctl_policy()");
    const auto policyEnd = zsh->find("_laptop_powerctl_gpu()");
    REQUIRE(policyStart != std::string::npos);
    REQUIRE(policyEnd != std::string::npos);
    REQUIRE(policyEnd > policyStart);
    const std::string policy = zsh->substr(policyStart, policyEnd - policyStart);
    const auto applyStart = policy.find("apply)");
    const auto showStart = policy.find("show)");
    REQUIRE(applyStart != std::string::npos);
    REQUIRE(showStart != std::string::npos);
    REQUIRE(showStart > applyStart);
    const std::string apply = policy.substr(applyStart, showStart - applyStart);
    const std::string show = policy.substr(showStart);
    REQUIRE(apply.find("'--source=") != std::string::npos);
    REQUIRE(apply.find("'--dry-run[") != std::string::npos);
    REQUIRE(apply.find("'--json[print JSON]'") != std::string::npos);
    REQUIRE(show.find("'--source=") != std::string::npos);
    REQUIRE(show.find("'--json[print JSON]'") != std::string::npos);
    const auto gpuStart = zsh->find("_laptop_powerctl_gpu()");
    const auto chargeStart = zsh->find("_laptop_powerctl_charge()");
    REQUIRE(gpuStart != std::string::npos);
    REQUIRE(chargeStart != std::string::npos);
    REQUIRE(chargeStart > gpuStart);
    const std::string gpu = zsh->substr(gpuStart, chargeStart - gpuStart);
    const auto gpuOptionsStart = gpu.find("on|off|load|unload)");
    const auto pinStart = gpu.find("pin)");
    REQUIRE(gpuOptionsStart != std::string::npos);
    REQUIRE(pinStart != std::string::npos);
    REQUIRE(pinStart > gpuOptionsStart);
    const std::string gpuOptions = gpu.substr(gpuOptionsStart, pinStart - gpuOptionsStart);
    REQUIRE(gpuOptions.find("'--dry-run[") != std::string::npos);
    REQUIRE(gpuOptions.find("'--json[print JSON]'") != std::string::npos);
    const auto watchStart = zsh->find("_laptop_powerctl_watch()");
    const auto watchEnd = zsh->find("_laptop_powerctl_config()");
    REQUIRE(watchStart != std::string::npos);
    REQUIRE(watchEnd != std::string::npos);
    REQUIRE(watchEnd > watchStart);
    const std::string watch = zsh->substr(watchStart, watchEnd - watchStart);
    REQUIRE(watch.find("status) _arguments '--json[print JSON]'") != std::string::npos);

    const auto fish = laptop_powerctl::completion("fish");
    REQUIRE(fish.has_value());
    REQUIRE(fish->find("__fish_seen_subcommand_from policy; and __fish_seen_subcommand_from "
                       "apply' -l json") != std::string::npos);
    REQUIRE(fish->find("__fish_seen_subcommand_from policy; and __fish_seen_subcommand_from "
                       "show' -l json") != std::string::npos);
    REQUIRE(fish->find("__fish_seen_subcommand_from policy; and __fish_seen_subcommand_from "
                       "show' -l source") != std::string::npos);
    REQUIRE(fish->find("__fish_seen_subcommand_from watch; and __fish_seen_subcommand_from "
                       "status' -l json") != std::string::npos);
    REQUIRE(fish->find("__fish_seen_subcommand_from gpu; and __fish_seen_subcommand_from "
                       "on off load unload' -l json") != std::string::npos);
}

TEST_CASE("man page lists every helper operation") {
    std::ifstream man{LAPTOP_POWERCTL_MAN_PAGE};
    const std::string text{std::istreambuf_iterator<char>{man}, std::istreambuf_iterator<char>{}};
    for (const auto* operation : {"gpu-on",
                                  "gpu-off",
                                  "gpu-off-clear",
                                  "gpu-unload",
                                  "gpu-load",
                                  "gpu-pm",
                                  "pm-set",
                                  "profile-set",
                                  "ppd-action",
                                  "usb-autosuspend",
                                  "usb-autosuspend-device",
                                  "usb-autosuspend-clear",
                                  "cpu-power",
                                  "brightness-set",
                                  "charge-set",
                                  "conservation-set"})
        REQUIRE(text.find(operation) != std::string::npos);
}
