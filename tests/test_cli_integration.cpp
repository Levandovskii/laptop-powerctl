#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <expected>
#include <fcntl.h>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

#include "laptop-powerctl/exec.hpp"
#include "laptop-powerctl/version.hpp"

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

std::filesystem::path makeGpuSysfs(const std::filesystem::path& root,
                                   std::string_view vendor,
                                   bool acpiPath,
                                   bool modules,
                                   bool driver) {
    const auto sysfs = root / "sys";
    const auto device = sysfs / "bus/pci/devices/0000:01:00.0";
    writeFile(device / "vendor", std::string{vendor} + "\n");
    writeFile(device / "class", "0x030000\n");
    writeFile(device / "boot_vga", "0\n");
    if (acpiPath)
        writeFile(device / "firmware_node/path", "\\_SB_.PC00.PEG1.PEGP\n");
    std::filesystem::create_directories(sysfs / "class/drm");
    if (modules)
        std::filesystem::create_directories(sysfs / "module/nvidia_drm");
    if (driver) {
        std::filesystem::create_directories(root / "drivers/nvidia");
        std::filesystem::create_directory_symlink(root / "drivers/nvidia", device / "driver");
    }
    return sysfs;
}

struct CliEnv {
    TempDir dir;
    std::vector<std::unique_ptr<EnvGuard>> guards;
    std::filesystem::path config;
    std::filesystem::path sysType;
    std::filesystem::path sysGpu;
    std::filesystem::path helper;
    std::filesystem::path hookLog;
    std::filesystem::path helperLog;
    std::filesystem::path ppdLog;
    std::filesystem::path notifyLog;

    CliEnv() {
        const auto bin = dir.path / "bin";
        const auto fixtures = std::filesystem::current_path() / "tests" / "fixtures";
        sysType = fixtures / "sys_type";
        sysGpu = fixtures / "sys_gpu_unloaded";
        config = dir.path / "test.conf";
        hookLog = dir.path / "hook.log";
        helperLog = dir.path / "helper.log";
        ppdLog = dir.path / "ppd.log";
        notifyLog = dir.path / "notify.log";

        helper = bin / "laptop-powerctl-helper";
        writeFile(helper,
                  "#!/bin/sh\n"
                  "printf '%s\\n' \"$*\" >> \"$FAKE_HELPER_LOG\"\n"
                  "exit 0\n",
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
        std::filesystem::create_directories(dir.path / "config");
        const std::string hookOnAc = std::format("printf 'ac\\n' >> \"{}\"", hookLog.string());
        const std::string hookOnBattery =
            std::format("printf 'battery\\n' >> \"{}\"", hookLog.string());
        writeFile(config,
                  std::format("AC_PROFILE = performance\n"
                              "BATTERY_PROFILE = power-saver\n"
                              "HOOK_ON_AC = {}\n"
                              "HOOK_ON_BATTERY = {}\n"
                              "HOOK_TIMEOUT = 5\n"
                              "TRICKLE_CHARGE = on\n"
                              "GPU_OFF_METHOD = acpi\n"
                              "NOTIFY = 1\n"
                              "POLL_INTERVAL_MS = 2000\n",
                              hookOnAc,
                              hookOnBattery));

        set("PATH", bin.string() + ":/usr/bin:/bin");
        set("XDG_RUNTIME_DIR", (dir.path / "run").string());
        set("XDG_CONFIG_HOME", (dir.path / "config").string());
        set("LAPTOP_POWERCTL_SYSTEM_CONFIG", "/nonexistent/laptop-powerctl.conf");
        set("LAPTOP_POWERCTL_HELPER", helper.string());
        set("FAKE_HELPER_LOG", helperLog.string());
        set("FAKE_PPD_LOG", ppdLog.string());
        set("FAKE_NOTIFY_LOG", notifyLog.string());
    }

    void set(std::string name, std::string value) {
        guards.push_back(std::make_unique<EnvGuard>(std::move(name), std::move(value)));
    }

    std::expected<laptop_powerctl::CommandOutput, laptop_powerctl::Error>
    run(std::vector<std::string> arguments) const {
        std::vector<std::string> command{LAPTOP_POWERCTL_BINARY};
        command.insert(command.end(), arguments.begin(), arguments.end());
        return laptop_powerctl::runCaptured(command);
    }

    std::string log(const std::filesystem::path& path) const {
        return readFile(path);
    }
};

bool hasGpuHolders(const CliEnv& env,
                   const std::filesystem::path& config,
                   const std::filesystem::path& sysfs) {
    const auto status =
        env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    return status.has_value() && status->text.find("\"busy\":[]") == std::string::npos;
}

}

TEST_CASE("policy dry run reports the resolved profile") {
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
    REQUIRE(output->text.find("ppd-action trickle_charge on") != std::string::npos);
}

TEST_CASE("policy apply drives the helper, the hook and the notification") {
    const CliEnv env;
    const auto output =
        env.run({"--config", env.config.string(), "policy", "apply", "--source", "battery"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    const auto helper = env.log(env.helperLog);
    REQUIRE(helper.find("profile-set power-saver") != std::string::npos);
    REQUIRE(helper.find("ppd-action trickle_charge on") != std::string::npos);
    REQUIRE(env.log(env.hookLog).find("battery") != std::string::npos);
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
    REQUIRE(policy->text.find("\"hook_timeout\":5") != std::string::npos);
    REQUIRE(policy->text.find("\"hook_on_ac\":\"") != std::string::npos);
    REQUIRE(policy->text.find("\"hook_on_battery\":\"printf") != std::string::npos);

    const auto config = env.run({"--config", env.config.string(), "config", "show", "--json"});
    REQUIRE(config.has_value());
    REQUIRE(config->status == 0);
    REQUIRE(config->text.find("\"AC_PROFILE\"") != std::string::npos);
    REQUIRE(config->text.find("\"BATTERY_PROFILE\"") != std::string::npos);
    REQUIRE(config->text.find("\"HOOK_ON_AC\"") != std::string::npos);
    REQUIRE(config->text.find("\"HOOK_TIMEOUT\"") != std::string::npos);
    REQUIRE(config->text.find("\"AC_GPU\"") != std::string::npos);
    REQUIRE(config->text.find("\"BATTERY_GPU\"") != std::string::npos);
    REQUIRE(config->text.find("\"GPU_OFF_METHOD\"") != std::string::npos);
    REQUIRE(config->text.find("\"GPU_ECO\"") == std::string::npos);
}

TEST_CASE("gpu status reports the resolved acpi method") {
    const CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "acpi", "0x10de", true, true, false);
    const auto status = env.run(
        {"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(status.has_value());
    REQUIRE(status->status == 0);
    REQUIRE(status->text.find("\"state\":\"loaded\"") != std::string::npos);
    REQUIRE(status->text.find("\"vendor\":\"nvidia\"") != std::string::npos);
    REQUIRE(status->text.find("\"method\":\"acpi\"") != std::string::npos);
    REQUIRE(status->text.find("\"acpi_path\":\"\\\\_SB_.PC00.PEG1.PEGP\"") != std::string::npos);
    REQUIRE(status->text.find("\"functions\":[\"0000:01:00.0\"]") != std::string::npos);
    const bool holders = status->text.find("\"busy\":[]") == std::string::npos;
    if (std::filesystem::exists("/proc/acpi/call")) {
        REQUIRE(status->text.find(holders ? "\"reason\":\"busy\"" : "\"reason\":\"\"") !=
                std::string::npos);
        REQUIRE(status->text.find(holders ? "\"safe_to_off\":false" : "\"safe_to_off\":true") !=
                std::string::npos);
    } else {
        REQUIRE(status->text.find("\"reason\":\"acpi-call-missing\"") != std::string::npos);
    }
}

TEST_CASE("gpu status reports device holders as busy") {
    const CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "holder", "0x1002", false, false, false);
    const auto card = sysfs / "class/drm/card1";
    writeFile(card / "dev", "1:3\n");
    std::filesystem::create_directory_symlink(sysfs / "bus/pci/devices/0000:01:00.0",
                                              card / "device");
    const auto config = env.dir.path / "holder.conf";
    writeFile(config, "GPU_OFF_METHOD = auto\n");

    const int descriptor = ::open("/dev/null", O_RDONLY);
    REQUIRE(descriptor >= 0);
    const auto status =
        env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    ::close(descriptor);
    REQUIRE(status.has_value());
    REQUIRE(status->status == 0);
    REQUIRE(status->text.find("\"reason\":\"busy\"") != std::string::npos);
    const auto field = status->text.find("\"busy\":[");
    REQUIRE(field != std::string::npos);
    const auto end = status->text.find(']', field);
    REQUIRE(end != std::string::npos);
    const auto holders = status->text.substr(field, end - field);
    REQUIRE(holders.find(std::to_string(getpid())) != std::string::npos);
}

TEST_CASE("gpu power and module commands use the configured method") {
    const CliEnv env;
    const auto acpi = makeGpuSysfs(env.dir.path / "acpi", "0x10de", true, true, false);
    if (hasGpuHolders(env, env.config, acpi)) {
        const auto off = env.run(
            {"--config", env.config.string(), "--root", acpi.string(), "gpu", "off", "--dry-run"});
        REQUIRE(off.has_value());
        REQUIRE(off->status == (std::filesystem::exists("/proc/acpi/call") ? 3 : 1));
        const auto unload =
            env.run({"--config", env.config.string(), "--root", acpi.string(), "gpu", "unload"});
        REQUIRE(unload.has_value());
        REQUIRE(unload->status == 3);
        return;
    }
    if (std::filesystem::exists("/proc/acpi/call")) {
        const auto on = env.run(
            {"--config", env.config.string(), "--root", acpi.string(), "gpu", "on", "--dry-run"});
        REQUIRE(on.has_value());
        REQUIRE(on->status == 0);
        REQUIRE(on->text.find("gpu-on") != std::string::npos);
        REQUIRE(on->text.find(env.helper.string()) != std::string::npos);

        const auto off = env.run(
            {"--config", env.config.string(), "--root", acpi.string(), "gpu", "off", "--dry-run"});
        REQUIRE(off.has_value());
        REQUIRE(off->status == 0);
        REQUIRE(off->text.find("gpu-off") != std::string::npos);

        const auto applied =
            env.run({"--config", env.config.string(), "--root", acpi.string(), "gpu", "off"});
        REQUIRE(applied.has_value());
        REQUIRE(applied->status == 0);
        REQUIRE(env.log(env.helperLog).find("gpu-off") != std::string::npos);
    }

    const auto unload =
        env.run({"--config", env.config.string(), "--root", acpi.string(), "gpu", "unload"});
    REQUIRE(unload.has_value());
    REQUIRE(unload->status == 0);
    REQUIRE(env.log(env.helperLog).find("gpu-unload") != std::string::npos);

    const auto load =
        env.run({"--config", env.config.string(), "--root", acpi.string(), "gpu", "load"});
    REQUIRE(load.has_value());
    REQUIRE(load->status == 0);
    REQUIRE(env.log(env.helperLog).find("gpu-load") != std::string::npos);
}

TEST_CASE("gpu power follows runtime pm when configured") {
    const CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "runtime", "0x1002", false, false, false);
    const auto runtime = env.dir.path / "runtime.conf";
    writeFile(runtime, "GPU_OFF_METHOD = runtime-pm\n");
    const bool holders = hasGpuHolders(env, runtime, sysfs);

    const auto off = env.run(
        {"--config", runtime.string(), "--root", sysfs.string(), "gpu", "off", "--dry-run"});
    REQUIRE(off.has_value());
    if (holders) {
        REQUIRE(off->status == 3);
    } else {
        REQUIRE(off->status == 0);
        REQUIRE(off->text.find("gpu-pm auto") != std::string::npos);
    }

    const auto on =
        env.run({"--config", runtime.string(), "--root", sysfs.string(), "gpu", "on", "--dry-run"});
    REQUIRE(on.has_value());
    REQUIRE(on->status == 0);
    REQUIRE(on->text.find("gpu-pm on") != std::string::npos);

    const auto applied =
        env.run({"--config", runtime.string(), "--root", sysfs.string(), "gpu", "off"});
    REQUIRE(applied.has_value());
    if (holders) {
        REQUIRE(applied->status == 3);
    } else {
        REQUIRE(applied->status == 0);
        REQUIRE(env.log(env.helperLog).find("gpu-pm auto") != std::string::npos);
    }

    const auto status = env.run(
        {"--config", runtime.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(status.has_value());
    REQUIRE(status->status == 0);
    REQUIRE(status->text.find("\"method\":\"runtime-pm\"") != std::string::npos);
    REQUIRE(status->text.find(holders ? "\"safe_to_off\":false" : "\"safe_to_off\":true") !=
            std::string::npos);
}

TEST_CASE("gpu run powers on, runs and powers off") {
    const CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "runtime", "0x1002", false, false, false);
    const auto runtime = env.dir.path / "runtime.conf";
    writeFile(runtime, "GPU_OFF_METHOD = runtime-pm\n");

    const auto run = env.run({"--config",
                              runtime.string(),
                              "--root",
                              sysfs.string(),
                              "gpu",
                              "run",
                              "sh",
                              "-c",
                              "exit 7"});
    REQUIRE(run.has_value());
    REQUIRE(run->status == 7);
    const auto calls = env.log(env.helperLog);
    const auto on = calls.find("gpu-pm on");
    REQUIRE(on != std::string::npos);
    if (!hasGpuHolders(env, runtime, sysfs)) {
        const auto off = calls.find("gpu-pm auto");
        REQUIRE(off != std::string::npos);
        REQUIRE(on < off);
    }
}

TEST_CASE("gpu status reports a missing method") {
    const CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "plain", "0x10de", false, false, false);
    const auto automatic = env.dir.path / "auto.conf";
    writeFile(automatic, "GPU_OFF_METHOD = auto\n");
    const auto status = env.run(
        {"--config", automatic.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(status.has_value());
    REQUIRE(status->status == 0);
    REQUIRE(status->text.find("\"method\":\"none\"") != std::string::npos);
    REQUIRE(status->text.find("\"safe_to_off\":false") != std::string::npos);
    REQUIRE(status->text.find("\"reason\":\"method-none\"") != std::string::npos);

    const auto missingPath = env.run(
        {"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(missingPath.has_value());
    REQUIRE(missingPath->status == 0);
    REQUIRE(missingPath->text.find("\"reason\":\"no-acpi-path\"") != std::string::npos);

    const auto bound = makeGpuSysfs(env.dir.path / "bound", "0x1002", false, false, true);
    const auto runtime = env.dir.path / "runtime.conf";
    writeFile(runtime, "GPU_OFF_METHOD = runtime-pm\n");
    const auto boundStatus = env.run(
        {"--config", runtime.string(), "--root", bound.string(), "gpu", "status", "--json"});
    REQUIRE(boundStatus.has_value());
    REQUIRE(boundStatus->status == 0);
    REQUIRE(boundStatus->text.find("\"safe_to_off\":false") != std::string::npos);
    const bool holders = boundStatus->text.find("\"busy\":[]") == std::string::npos;
    REQUIRE(boundStatus->text.find(holders ? "\"reason\":\"busy\""
                                           : "\"reason\":\"driver-bound\"") != std::string::npos);
}

TEST_CASE("an ambiguous gpu setup is an error") {
    const CliEnv env;
    const auto sysfs = std::filesystem::current_path() / "tests" / "fixtures" / "sys_gpu_ambiguous";
    const auto status = env.run({"--root", sysfs.string(), "gpu", "status"});
    REQUIRE(status.has_value());
    REQUIRE(status->status == 1);
    REQUIRE(status->text.find("more than one discrete GPU found") != std::string::npos);

    const auto report = env.run({"--root", sysfs.string(), "status"});
    REQUIRE(report.has_value());
    REQUIRE(report->status == 1);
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
    REQUIRE(env.log(env.hookLog).find("ac") != std::string::npos);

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
    REQUIRE(version->text == std::string{"laptop-powerctl "} + LAPTOP_POWERCTL_VERSION + "\n");

    const auto help = env.run({"--help"});
    REQUIRE(help.has_value());
    REQUIRE(help->status == 0);
    REQUIRE(help->text.find("usage:") != std::string::npos);

    const auto bad = env.run({"--definitely-not-an-option"});
    REQUIRE(bad.has_value());
    REQUIRE(bad->status == 2);
}
