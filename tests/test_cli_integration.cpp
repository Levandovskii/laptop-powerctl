#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

#include "niri-powerctl/exec.hpp"
#include "niri-powerctl/version.hpp"

namespace {

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        const std::string pattern{
            (std::filesystem::temp_directory_path() / "niri-powerctl-cli-XXXXXX").string()};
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

void writeFile(const std::filesystem::path& path, const std::string& content, mode_t mode = 0644) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file{path, std::ios::binary};
    file << content;
    file.close();
    ::chmod(path.c_str(), mode);
}

std::string readFile(const std::filesystem::path& path) {
    std::ifstream file{path, std::ios::binary};
    if (!file)
        return {};
    return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

struct CliEnv {
    TempDir dir;
    std::vector<std::unique_ptr<EnvGuard>> guards;
    std::filesystem::path config;
    std::filesystem::path sysType;
    std::filesystem::path sysGpu;
    std::filesystem::path helper;
    std::filesystem::path niriLog;
    std::filesystem::path helperLog;
    std::filesystem::path ppdLog;
    std::filesystem::path notifyLog;

    CliEnv() {
        const auto bin = dir.path / "bin";
        const auto fixtures = std::filesystem::current_path() / "tests" / "fixtures";
        sysType = fixtures / "sys_type";
        sysGpu = fixtures / "sys_gpu_unloaded";
        config = dir.path / "test.conf";
        niriLog = dir.path / "niri.log";
        helperLog = dir.path / "helper.log";
        ppdLog = dir.path / "ppd.log";
        notifyLog = dir.path / "notify.log";

        helper = bin / "niri-powerctl-helper";
        writeFile(helper,
                  "#!/bin/sh\n"
                  "printf '%s\\n' \"$*\" >> \"$FAKE_HELPER_LOG\"\n"
                  "exit 0\n",
                  0755);
        writeFile(bin / "niri",
                  "#!/bin/sh\n"
                  "if [ \"$1\" = msg ] && [ \"$2\" = outputs ]; then\n"
                  "    cat \"$FAKE_NIRI_OUTPUTS\"\n"
                  "    exit 0\n"
                  "fi\n"
                  "if [ \"$1\" = msg ] && [ \"$2\" = output ]; then\n"
                  "    printf '%s\\n' \"$*\" >> \"$FAKE_NIRI_LOG\"\n"
                  "    exit 0\n"
                  "fi\n"
                  "exit 1\n",
                  0755);
        writeFile(bin / "powerprofilesctl",
                  "#!/bin/sh\n"
                  "printf '%s\\n' \"$*\" >> \"$FAKE_PPD_LOG\"\n"
                  "if [ \"$1\" = get ]; then echo balanced; fi\n"
                  "exit 0\n",
                  0755);
        writeFile(bin / "notify-send",
                  "#!/bin/sh\n"
                  "printf '%s\\n' \"$*\" >> \"$FAKE_NOTIFY_LOG\"\n"
                  "exit 0\n",
                  0755);

        std::filesystem::create_directories(dir.path / "run");
        std::filesystem::create_directories(dir.path / "config" / "niri");
        writeFile(config,
                  "AC_PROFILE = performance\n"
                  "BATTERY_PROFILE = power-saver\n"
                  "OUTPUT_NAME = eDP-1\n"
                  "AC_MODE = 1920x1080@144.000\n"
                  "BATTERY_MODE = 1920x1080@60.000\n"
                  "AC_VRR = 1\n"
                  "BATTERY_VRR = 0\n"
                  "TRICKLE_CHARGE = on\n"
                  "NOTIFY = 1\n"
                  "POLL_INTERVAL_MS = 2000\n");

        set("PATH", bin.string() + ":/usr/bin:/bin");
        set("NIRI_SOCKET", "test-socket");
        set("XDG_RUNTIME_DIR", (dir.path / "run").string());
        set("XDG_CONFIG_HOME", (dir.path / "config").string());
        set("NIRI_POWERCTL_SYSTEM_CONFIG", "/nonexistent/niri-powerctl.conf");
        set("NIRI_POWERCTL_HELPER", helper.string());
        set("FAKE_NIRI_OUTPUTS", (fixtures / "niri_outputs.txt").string());
        set("FAKE_NIRI_LOG", niriLog.string());
        set("FAKE_HELPER_LOG", helperLog.string());
        set("FAKE_PPD_LOG", ppdLog.string());
        set("FAKE_NOTIFY_LOG", notifyLog.string());
    }

    void set(std::string name, std::string value) {
        guards.push_back(std::make_unique<EnvGuard>(std::move(name), std::move(value)));
    }

    std::expected<niri_powerctl::CommandOutput, niri_powerctl::Error>
    run(std::vector<std::string> arguments) const {
        std::vector<std::string> command{NIRI_POWERCTL_BINARY};
        command.insert(command.end(), arguments.begin(), arguments.end());
        return niri_powerctl::runCaptured(command);
    }

    std::string log(const std::filesystem::path& path) const {
        return readFile(path);
    }
};

}

TEST_CASE("policy dry run reports the resolved profile and display") {
    const CliEnv env;
    const auto output = env.run({"--config",
                                 env.config.string(),
                                 "--root",
                                 env.sysType.string(),
                                 "policy",
                                 "apply",
                                 "--source",
                                 "battery",
                                 "--dry-run"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("would set profile=power-saver") != std::string::npos);
    REQUIRE(output->text.find("mode 1920x1080@60.000") != std::string::npos);
    REQUIRE(output->text.find("vrr off") != std::string::npos);
    REQUIRE(output->text.find("ppd-action trickle_charge on") != std::string::npos);
}

TEST_CASE("policy apply drives the helper, niri and notification") {
    const CliEnv env;
    const auto output =
        env.run({"--config", env.config.string(), "policy", "apply", "--source", "battery"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    const auto helper = env.log(env.helperLog);
    REQUIRE(helper.find("profile-set power-saver") != std::string::npos);
    REQUIRE(helper.find("ppd-action trickle_charge on") != std::string::npos);
    const auto niri = env.log(env.niriLog);
    REQUIRE(niri.find("msg output eDP-1 mode 1920x1080@60.000") != std::string::npos);
    REQUIRE(niri.find("vrr off") != std::string::npos);
    REQUIRE(env.log(env.notifyLog).find("Power: battery") != std::string::npos);
}

TEST_CASE("policy show and config show produce JSON") {
    const CliEnv env;
    const auto policy = env.run(
        {"--config", env.config.string(), "policy", "show", "--source", "battery", "--json"});
    REQUIRE(policy.has_value());
    REQUIRE(policy->status == 0);
    REQUIRE(policy->text.find("\"source\":\"battery\"") != std::string::npos);
    REQUIRE(policy->text.find("\"profile\":\"power-saver\"") != std::string::npos);
    REQUIRE(policy->text.find("\"mode\":\"1920x1080@60.000\"") != std::string::npos);

    const auto config = env.run({"--config", env.config.string(), "config", "show", "--json"});
    REQUIRE(config.has_value());
    REQUIRE(config->status == 0);
    REQUIRE(config->text.find("\"AC_PROFILE\"") != std::string::npos);
    REQUIRE(config->text.find("\"BATTERY_PROFILE\"") != std::string::npos);
}

TEST_CASE("display get and set use niri") {
    const CliEnv env;
    const auto get = env.run({"--config", env.config.string(), "display", "get", "--json"});
    REQUIRE(get.has_value());
    REQUIRE(get->status == 0);
    REQUIRE(get->text.find("\"output\":\"eDP-1\"") != std::string::npos);
    REQUIRE(get->text.find("\"mode\":\"1920x1080@144.000\"") != std::string::npos);

    const auto dry = env.run(
        {"--config", env.config.string(), "display", "set", "--refresh", "60", "--dry-run"});
    REQUIRE(dry.has_value());
    REQUIRE(dry->status == 0);
    REQUIRE(dry->text.find("mode 1920x1080@60.000") != std::string::npos);

    const auto vrr =
        env.run({"--config", env.config.string(), "display", "set", "--vrr", "on", "--dry-run"});
    REQUIRE(vrr.has_value());
    REQUIRE(vrr->status == 0);
    REQUIRE(vrr->text.find("vrr on") != std::string::npos);
}

TEST_CASE("session set and get rewrite the include") {
    const CliEnv env;
    const auto normal = env.run({"session", "set", "normal"});
    REQUIRE(normal.has_value());
    REQUIRE(normal->status == 0);
    const auto normalGet = env.run({"session", "get"});
    REQUIRE(normalGet->text.find("normal") != std::string::npos);

    const auto eco = env.run({"--root", env.sysType.string(), "session", "set", "eco"});
    REQUIRE(eco.has_value());
    REQUIRE(eco->status == 0);
    const auto ecoGet = env.run({"session", "get"});
    REQUIRE(ecoGet->text.find("eco") != std::string::npos);
    REQUIRE(readFile(env.dir.path / "config" / "niri" / "power-mode.kdl")
                .find("managed by niri-powerctl: eco") != std::string::npos);

    const auto automatic = env.run({"--root", env.sysType.string(), "session", "set", "auto"});
    REQUIRE(automatic.has_value());
    REQUIRE(automatic->status == 0);
    const auto automaticGet = env.run({"session", "get"});
    REQUIRE(automaticGet->text.find("normal") != std::string::npos);
}

TEST_CASE("gpu status and dry run use the detected device") {
    const CliEnv env;
    const auto status = env.run({"--root", env.sysGpu.string(), "gpu", "status", "--json"});
    REQUIRE(status.has_value());
    REQUIRE(status->status == 0);
    REQUIRE(status->text.find("\"state\":\"unloaded\"") != std::string::npos);
    REQUIRE(status->text.find("\"vendor\":\"nvidia\"") != std::string::npos);

    const auto on = env.run({"--root", env.sysGpu.string(), "gpu", "on", "--dry-run"});
    REQUIRE(on.has_value());
    REQUIRE(on->status == 0);
    REQUIRE(on->text.find("gpu-on") != std::string::npos);
    REQUIRE(on->text.find(env.helper.string()) != std::string::npos);

    const auto off = env.run({"--root", env.sysGpu.string(), "gpu", "off", "--dry-run"});
    REQUIRE(off.has_value());
    REQUIRE(off->status == 0);

    const auto run = env.run({"--root", env.sysGpu.string(), "gpu", "run", "true"});
    REQUIRE(run.has_value());
    REQUIRE(run->status == 0);
    REQUIRE(env.log(env.helperLog).find("gpu-on") != std::string::npos);
}

TEST_CASE("status JSON reports the fake source and profile") {
    const CliEnv env;
    const auto output = env.run({"--root", env.sysType.string(), "status", "--json"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("\"source\":\"ac\"") != std::string::npos);
    REQUIRE(output->text.find("\"profile\":\"balanced\"") != std::string::npos);
    REQUIRE(output->text.find("\"gpu\":\"none\"") != std::string::npos);
}

TEST_CASE("watch once applies the policy and status has no daemon") {
    const CliEnv env;
    const auto once = env.run(
        {"--config", env.config.string(), "--root", env.sysType.string(), "watch", "--once"});
    REQUIRE(once.has_value());
    REQUIRE(once->status == 0);
    REQUIRE(env.log(env.helperLog).find("profile-set performance") != std::string::npos);
    REQUIRE(env.log(env.niriLog).find("mode 1920x1080@144.000") != std::string::npos);

    const auto status = env.run({"watch", "status"});
    REQUIRE(status.has_value());
    REQUIRE(status->status == 0);
    REQUIRE(status->text.find("no") != std::string::npos);

    const auto reload = env.run({"watch", "reload"});
    REQUIRE(reload.has_value());
    REQUIRE(reload->status == 1);
}

TEST_CASE("global options are parsed before the command") {
    const CliEnv env;
    const auto version = env.run({"--version"});
    REQUIRE(version.has_value());
    REQUIRE(version->status == 0);
    REQUIRE(version->text == std::string{"niri-powerctl "} + NIRI_POWERCTL_VERSION + "\n");

    const auto help = env.run({"--help"});
    REQUIRE(help.has_value());
    REQUIRE(help->status == 0);
    REQUIRE(help->text.find("usage:") != std::string::npos);

    const auto bad = env.run({"--definitely-not-an-option"});
    REQUIRE(bad.has_value());
    REQUIRE(bad->status == 2);
}
