#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdlib>
#include <expected>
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
#include "laptop-powerctl/power.hpp"
#include "laptop-powerctl/version.hpp"
#include "laptop-powerctl/watch.hpp"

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

std::string requireSingleJsonObject(std::string_view text) {
    REQUIRE_FALSE(text.empty());
    REQUIRE(text.back() == '\n');
    const auto body = text.substr(0, text.size() - 1);
    REQUIRE(body.find('\n') == std::string_view::npos);
    REQUIRE(body.front() == '{');
    REQUIRE(body.back() == '}');
    int depth{0};
    bool inString{false};
    bool escaped{false};
    for (const char symbol : body) {
        if (inString) {
            if (escaped)
                escaped = false;
            else if (symbol == '\\')
                escaped = true;
            else if (symbol == '"')
                inString = false;
            continue;
        }
        if (symbol == '"')
            inString = true;
        else if (symbol == '{')
            ++depth;
        else if (symbol == '}')
            --depth;
        REQUIRE(depth >= 0);
    }
    REQUIRE_FALSE(inString);
    REQUIRE(depth == 0);
    return std::string{body};
}

void addProcHolder(const std::filesystem::path& procRoot,
                   pid_t pid,
                   std::string_view name,
                   const std::filesystem::path& device) {
    const auto directory = procRoot / std::to_string(pid);
    writeFile(directory / "comm", std::string{name} + "\n");
    std::filesystem::create_directories(directory / "fd");
    std::filesystem::create_symlink(device, directory / "fd/0");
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
    std::filesystem::path hooksDir;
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
        hooksDir = dir.path / "hooks.d";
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
        std::filesystem::create_directories(dir.path / "home");
        writeFile(config,
                  "AC_PROFILE = performance\n"
                  "BATTERY_PROFILE = power-saver\n"
                  "HOOK_TIMEOUT = 5\n"
                  "TRICKLE_CHARGE = on\n"
                  "GPU_OFF_METHOD = acpi\n"
                  "NOTIFY = 1\n"
                  "POLL_INTERVAL_MS = 2000\n");
        writeFile(hooksDir / "10-record.sh",
                  std::format("#!/bin/sh\n"
                              "printf '%s\\n' \"$LAPTOP_POWERCTL_EVENT\" >> \"{}\"\n"
                              "printf '%s hook\\n' \"$LAPTOP_POWERCTL_EVENT\"\n",
                              hookLog.string()),
                  0755);

        set("PATH", bin.string() + ":/usr/bin:/bin");
        set("HOME", (dir.path / "home").string());
        set("XDG_RUNTIME_DIR", (dir.path / "run").string());
        set("LAPTOP_POWERCTL_RUN_DIR", (dir.path / "run").string());
        set("XDG_CONFIG_HOME", (dir.path / "config").string());
        set("DBUS_SESSION_BUS_ADDRESS", "unix:path=" + (dir.path / "test-bus").string());
        set("LAPTOP_POWERCTL_HOOKS_DIR", hooksDir.string());
        set("LAPTOP_POWERCTL_SYSTEM_CONFIG", "/nonexistent/laptop-powerctl.conf");
        set("LAPTOP_POWERCTL_HELPER", helper.string());
        set("LAPTOP_POWERCTL_PROC_ROOT", (fixtures / "proc_empty").string());
        set("LAPTOP_POWERCTL_DEV_ROOT", (fixtures / "dev_empty").string());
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

    struct Separated {
        int status{0};
        std::string out;
        std::string err;
    };

    Separated runSeparated(std::vector<std::string> arguments) const {
        const auto outPath = dir.path / "stdout.log";
        const auto errPath = dir.path / "stderr.log";
        std::string line = std::format("\"{}\"", LAPTOP_POWERCTL_BINARY);
        for (const auto& argument : arguments)
            line += std::format(" \"{}\"", argument);
        line += std::format(" > \"{}\" 2> \"{}\"", outPath.string(), errPath.string());
        const auto result =
            laptop_powerctl::runCaptured(std::vector<std::string>{"sh", "-c", line});
        Separated separated;
        separated.status = result ? result->status : -1;
        separated.out = readFile(outPath);
        separated.err = readFile(errPath);
        return separated;
    }

    std::string log(const std::filesystem::path& path) const {
        return readFile(path);
    }
};

void requireUserSession() {
    if (::geteuid() == 0)
        SKIP("root runs hooks and notifications differently");
}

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
    REQUIRE(output->text.find("would set profile power-saver") != std::string::npos);
    REQUIRE(output->text.find("would set trickle charge on") != std::string::npos);
    REQUIRE(output->text.find(env.helper.string()) == std::string::npos);
    REQUIRE(output->text.find("would run:") == std::string::npos);
}

TEST_CASE("policy apply drives the helper, the hook and the notification") {
    requireUserSession();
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
    REQUIRE(policy->text.find("\"ac_brightness\":\"keep\"") != std::string::npos);
    REQUIRE(policy->text.find("\"battery_brightness\":\"keep\"") != std::string::npos);
    REQUIRE(policy->text.find("\"backlight\":\"auto\"") != std::string::npos);
    REQUIRE(policy->text.find("\"charge_limit\":\"keep\"") != std::string::npos);
    REQUIRE(policy->text.find("hook_on_ac") == std::string::npos);
    REQUIRE(policy->text.find("hook_on_battery") == std::string::npos);

    const auto config = env.run({"--config", env.config.string(), "config", "show", "--json"});
    REQUIRE(config.has_value());
    REQUIRE(config->status == 0);
    REQUIRE(config->text.find("\"AC_PROFILE\"") != std::string::npos);
    REQUIRE(config->text.find("\"BATTERY_PROFILE\"") != std::string::npos);
    REQUIRE(config->text.find("\"HOOK_ON_AC\"") == std::string::npos);
    REQUIRE(config->text.find("\"HOOK_ON_BATTERY\"") == std::string::npos);
    REQUIRE(config->text.find("\"HOOK_TIMEOUT\"") != std::string::npos);
    REQUIRE(config->text.find("\"AC_GPU\"") != std::string::npos);
    REQUIRE(config->text.find("\"BATTERY_GPU\"") != std::string::npos);
    REQUIRE(config->text.find("\"GPU_OFF_METHOD\"") != std::string::npos);
    REQUIRE(config->text.find("\"AC_BRIGHTNESS\"") != std::string::npos);
    REQUIRE(config->text.find("\"BATTERY_BRIGHTNESS\"") != std::string::npos);
    REQUIRE(config->text.find("\"BACKLIGHT\"") != std::string::npos);
    REQUIRE(config->text.find("\"CHARGE_LIMIT\"") != std::string::npos);
    REQUIRE(config->text.find("\"GPU_ECO\"") == std::string::npos);
}

TEST_CASE("policy show lists the brightness keys") {
    const CliEnv env;
    const auto config = env.dir.path / "brightness.conf";
    writeFile(config,
              "AC_BRIGHTNESS = 40\n"
              "BATTERY_BRIGHTNESS = keep\n"
              "BACKLIGHT = intel_backlight\n");

    const auto text = env.run({"--config", config.string(), "policy", "show", "--source", "ac"});
    REQUIRE(text.has_value());
    REQUIRE(text->status == 0);
    REQUIRE(text->text.find("ac_brightness: 40") != std::string::npos);
    REQUIRE(text->text.find("battery_brightness: keep") != std::string::npos);
    REQUIRE(text->text.find("backlight: intel_backlight") != std::string::npos);
    REQUIRE(text->text.find("charge_limit: keep") != std::string::npos);
    REQUIRE(text->text.find("conservation_mode: auto") != std::string::npos);

    const auto json =
        env.run({"--config", config.string(), "policy", "show", "--source", "ac", "--json"});
    REQUIRE(json.has_value());
    REQUIRE(json->status == 0);
    REQUIRE(json->text.find("\"ac_brightness\":\"40\"") != std::string::npos);
    REQUIRE(json->text.find("\"backlight\":\"intel_backlight\"") != std::string::npos);
    REQUIRE(json->text.find("\"conservation_mode\":\"auto\"") != std::string::npos);
}

TEST_CASE("hook list shows every entry and its state") {
    const CliEnv env;
    writeFile(env.hooksDir / "30-disabled.sh", "#!/bin/sh\nexit 0\n");
    std::filesystem::create_directories(env.hooksDir / "40-directory");
    writeFile(env.hooksDir / ".hidden.sh", "#!/bin/sh\nexit 0\n", 0755);

    const auto output = env.run({"hook", "list"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find(env.hooksDir.string()) != std::string::npos);
    REQUIRE(output->text.find("10-record.sh  ok") != std::string::npos);
    REQUIRE(output->text.find("30-disabled.sh  not executable") != std::string::npos);
    REQUIRE(output->text.find("40-directory  skipped") != std::string::npos);
    REQUIRE(output->text.find(".hidden.sh  skipped") != std::string::npos);
}

TEST_CASE("hook list without a directory still succeeds") {
    CliEnv env;
    const auto missing = env.dir.path / "missing-hooks";
    env.set("LAPTOP_POWERCTL_HOOKS_DIR", missing.string());

    const auto output = env.run({"hook", "list"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find(missing.string()) != std::string::npos);
    REQUIRE(output->text.find("no hooks") != std::string::npos);
}

TEST_CASE("hook run executes the hooks for the event") {
    requireUserSession();
    const CliEnv env;
    const auto output = env.run({"hook", "run", "battery"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("hook 10-record.sh: battery hook") != std::string::npos);
    REQUIRE(env.log(env.hookLog).find("battery") != std::string::npos);
    REQUIRE(env.log(env.hookLog).find("ac") == std::string::npos);
}

TEST_CASE("hook run reports that root skips the hooks") {
    const CliEnv env;
    std::vector<std::string> command;
    if (::geteuid() != 0) {
        const auto probe = laptop_powerctl::runCaptured(
            std::vector<std::string>{"unshare", "--user", "--map-root-user", "true"});
        if (!probe || probe->status != 0)
            SKIP("a root user namespace is not available");
        command = {"unshare", "--user", "--map-root-user"};
    }
    command.push_back(LAPTOP_POWERCTL_BINARY);
    command.insert(command.end(), {"hook", "run", "ac"});
    const auto output = laptop_powerctl::runCaptured(command);
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("hooks are skipped as root") != std::string::npos);
    REQUIRE(env.log(env.hookLog).empty());
}

TEST_CASE("hook run fails when a hook fails") {
    requireUserSession();
    const CliEnv env;
    writeFile(env.hooksDir / "05-fail.sh", "#!/bin/sh\nexit 1\n", 0755);
    const auto output = env.run({"hook", "run", "ac"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 1);
    REQUIRE(env.log(env.hookLog).find("ac") != std::string::npos);
}

TEST_CASE("hook run rejects an unknown event") {
    const CliEnv env;
    const auto output = env.run({"hook", "run", "mains"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 2);
}

TEST_CASE("policy dry run prints hooks without executing them") {
    requireUserSession();
    const CliEnv env;
    const auto sentinel = env.dir.path / "hook.sentinel";
    writeFile(
        env.hooksDir / "30-sentinel.sh", "#!/bin/sh\ntouch " + sentinel.string() + "\n", 0755);

    const auto output = env.run({"policy", "apply", "--source", "ac", "--dry-run"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("would run hook: 30-sentinel.sh") != std::string::npos);
    REQUIRE_FALSE(std::filesystem::exists(sentinel));
}

TEST_CASE("the display example follows the power event") {
    CliEnv env;
    writeFile(env.dir.path / "bin" / "niri",
              "#!/bin/sh\n"
              "cat <<'JSON'\n"
              R"({"eDP-1":{"current_mode":1,"modes":[)"
              R"({"width":2560,"height":1600,"refresh_rate":60008},)"
              R"({"width":2560,"height":1600,"refresh_rate":165019}]}})"
              "\nJSON\n",
              0755);
    env.set("LAPTOP_POWERCTL_EVENT", "ac");
    const auto ac = laptop_powerctl::runCaptured(
        std::vector<std::string>{"sh", "contrib/display-niri.sh", "--dry-run"});
    REQUIRE(ac.has_value());
    REQUIRE(ac->status == 0);
    REQUIRE(ac->text.find("mode 2560x1600@165.019") != std::string::npos);
    REQUIRE(ac->text.find("vrr on") != std::string::npos);

    env.set("LAPTOP_POWERCTL_EVENT", "battery");
    const auto battery = laptop_powerctl::runCaptured(
        std::vector<std::string>{"sh", "contrib/display-niri.sh", "--dry-run"});
    REQUIRE(battery.has_value());
    REQUIRE(battery->status == 0);
    REQUIRE(battery->text.find("mode 2560x1600@60.008") != std::string::npos);
    REQUIRE(battery->text.find("vrr off") != std::string::npos);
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
    REQUIRE(status->text.find(holders ? "\"reason\":\"busy\"" : "\"reason\":\"\"") !=
            std::string::npos);
    REQUIRE(status->text.find(holders ? "\"safe_to_off\":false" : "\"safe_to_off\":true") !=
            std::string::npos);
}

TEST_CASE("gpu status text omits the acpi namespace path") {
    const CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "acpitext", "0x10de", true, true, false);
    const auto text =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status"});
    REQUIRE(text.has_value());
    REQUIRE(text->status == 0);
    REQUIRE(text->text.find("acpi: ") == std::string::npos);
    REQUIRE(text->text.find("vendor: nvidia") != std::string::npos);

    const auto json = env.run(
        {"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(json.has_value());
    REQUIRE(json->status == 0);
    REQUIRE(json->text.find("\"acpi_path\":\"\\\\_SB_.PC00.PEG1.PEGP\"") != std::string::npos);
}

TEST_CASE("gpu status reports device holders as busy") {
    CliEnv env;
    const auto procRoot = env.dir.path / "holder-proc";
    addProcHolder(procRoot, 4242, "holder", "/dev/null");
    env.set("LAPTOP_POWERCTL_PROC_ROOT", procRoot.string());
    const auto sysfs = makeGpuSysfs(env.dir.path / "holder", "0x1002", false, false, false);
    const auto card = sysfs / "class/drm/card1";
    writeFile(card / "dev", "1:3\n");
    std::filesystem::create_directory_symlink(sysfs / "bus/pci/devices/0000:01:00.0",
                                              card / "device");
    const auto config = env.dir.path / "holder.conf";
    writeFile(config, "GPU_OFF_METHOD = auto\n");

    const auto status =
        env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(status.has_value());
    REQUIRE(status->status == 0);
    REQUIRE(status->text.find("\"reason\":\"busy\"") != std::string::npos);
    REQUIRE(status->text.find(R"("busy":[{"pid":4242,"name":"holder"}])") != std::string::npos);
}

TEST_CASE("gpu status names the holders of the device") {
    CliEnv env;
    const auto procRoot = env.dir.path / "holders-proc";
    std::filesystem::create_directories(procRoot);
    env.set("LAPTOP_POWERCTL_PROC_ROOT", procRoot.string());
    const auto sysfs = makeGpuSysfs(env.dir.path / "holders", "0x1002", false, false, false);
    const auto card = sysfs / "class/drm/card1";
    writeFile(card / "dev", "1:7\n");
    std::filesystem::create_directory_symlink(sysfs / "bus/pci/devices/0000:01:00.0",
                                              card / "device");
    const auto config = env.dir.path / "holders.conf";
    writeFile(config, "GPU_OFF_METHOD = auto\n");

    const auto empty =
        env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(empty.has_value());
    REQUIRE(empty->status == 0);
    REQUIRE(empty->text.find("\"busy\":[]") != std::string::npos);
    const auto emptyText =
        env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", "status"});
    REQUIRE(emptyText.has_value());
    REQUIRE(emptyText->text.find("busy: no") != std::string::npos);

    addProcHolder(procRoot, 4242, "holder", "/dev/full");
    const auto one =
        env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(one.has_value());
    REQUIRE(one->status == 0);
    REQUIRE(one->text.find(R"("busy":[{"pid":4242,"name":"holder"}])") != std::string::npos);
    const auto oneText =
        env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", "status"});
    REQUIRE(oneText.has_value());
    REQUIRE(oneText->text.find("busy: yes") != std::string::npos);
    REQUIRE(oneText->text.find("pid 4242: holder") != std::string::npos);

    addProcHolder(procRoot, 5151, "holder", "/dev/full");
    const auto two =
        env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(two.has_value());
    REQUIRE(two->status == 0);
    REQUIRE(
        two->text.find(R"("busy":[{"pid":4242,"name":"holder"},{"pid":5151,"name":"holder"}])") !=
        std::string::npos);
    const auto twoText =
        env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", "status"});
    REQUIRE(twoText.has_value());
    REQUIRE(twoText->text.find("busy: yes") != std::string::npos);
    REQUIRE(twoText->text.find("pid 4242: holder") != std::string::npos);
    REQUIRE(twoText->text.find("pid 5151: holder") != std::string::npos);
}

TEST_CASE("dry run names every setting and never the helper") {
    requireUserSession();
    const CliEnv env;
    const auto sysfs = env.dir.path / "dryrun";
    writeFile(sysfs / "module/snd_hda_intel/parameters/power_save", "0\n");
    std::filesystem::create_directories(sysfs / "bus/usb/devices/1-1/power");
    writeFile(sysfs / "bus/usb/devices/1-1/power/control", "on\n");
    writeFile(sysfs / "bus/platform/devices/usb/usb_charging", "0\n");
    const auto config = env.dir.path / "dryrun.conf";
    writeFile(config,
              "AC_PROFILE = balanced\n"
              "BATTERY_PROFILE = power-saver\n"
              "AUDIO_POWER_SAVE = 1\n"
              "USB_AUTOSUSPEND = 1\n"
              "TRICKLE_CHARGE = off\n"
              "GPU_OFF_METHOD = none\n");

    const auto ac = env.run({"--config",
                             config.string(),
                             "--root",
                             sysfs.string(),
                             "policy",
                             "apply",
                             "--source",
                             "ac",
                             "--dry-run"});
    REQUIRE(ac.has_value());
    REQUIRE(ac->status == 0);
    REQUIRE(ac->text.find("would set profile balanced") != std::string::npos);
    REQUIRE(ac->text.find("would set audio power saving off") != std::string::npos);
    REQUIRE(ac->text.find("would set usb charging on") != std::string::npos);
    REQUIRE(ac->text.find("would set usb autosuspend on") != std::string::npos);
    REQUIRE(ac->text.find("would set trickle charge off") != std::string::npos);
    REQUIRE(ac->text.find("would run hook: 10-record.sh") != std::string::npos);
    REQUIRE(ac->text.find(env.helper.string()) == std::string::npos);
    REQUIRE(ac->text.find("would run:") == std::string::npos);

    const auto battery = env.run({"--config",
                                  config.string(),
                                  "--root",
                                  sysfs.string(),
                                  "policy",
                                  "apply",
                                  "--source",
                                  "battery",
                                  "--dry-run"});
    REQUIRE(battery.has_value());
    REQUIRE(battery->status == 0);
    REQUIRE(battery->text.find("would set profile power-saver") != std::string::npos);
    REQUIRE(battery->text.find("would set audio power saving on") != std::string::npos);
    REQUIRE(battery->text.find("would set usb charging off") != std::string::npos);
    REQUIRE(battery->text.find("would set usb autosuspend auto") != std::string::npos);
    REQUIRE(battery->text.find(env.helper.string()) == std::string::npos);
}

TEST_CASE("json dry runs write only json to stdout and plans to stderr") {
    const CliEnv env;
    const auto policy = env.runSeparated({"--config",
                                          env.config.string(),
                                          "--root",
                                          env.sysType.string(),
                                          "policy",
                                          "apply",
                                          "--source",
                                          "ac",
                                          "--dry-run",
                                          "--json"});
    REQUIRE(policy.status == 0);
    REQUIRE(
        requireSingleJsonObject(policy.out) ==
        R"({"source":"ac","ok":true,"gpu":{"state":"none","power":"unknown","method":"none"}})");
    REQUIRE(policy.err.find("would set profile performance") != std::string::npos);
    REQUIRE(policy.err.find("would set trickle charge on") != std::string::npos);

    const auto sysfs = makeGpuSysfs(env.dir.path / "jsongpu", "0x10de", true, true, false);
    const auto expectedGpu = std::string{R"({"state":"loaded","power":"unknown","method":"acpi"})"};
    for (const auto* subcommand : {"on", "off", "load", "unload"}) {
        const auto result = env.runSeparated({"--config",
                                              env.config.string(),
                                              "--root",
                                              sysfs.string(),
                                              "gpu",
                                              subcommand,
                                              "--dry-run",
                                              "--json"});
        REQUIRE(result.status == 0);
        REQUIRE(requireSingleJsonObject(result.out) == expectedGpu);
        REQUIRE(result.err.find("would ") != std::string::npos);
    }
    REQUIRE(env.log(env.helperLog).empty());

    const auto expectedCharge =
        std::string{R"({"device":"BAT1","limit":100,"start":95,"conservation":false,)"
                    R"("conservation_device":"VPC2004:00"})"};
    for (const auto& valueAndPlan : std::vector<std::pair<std::string, std::string>>{
             {"80", "would set charge limit 80% on BAT1"},
             {"on", "would set conservation mode on"},
             {"off", "would set conservation mode off"},
         }) {
        const auto result = env.runSeparated({"--config",
                                              env.config.string(),
                                              "--root",
                                              env.sysType.string(),
                                              "charge",
                                              "set",
                                              valueAndPlan.first,
                                              "--dry-run",
                                              "--json"});
        REQUIRE(result.status == 0);
        REQUIRE(requireSingleJsonObject(result.out) == expectedCharge);
        REQUIRE(result.err.find(valueAndPlan.second) != std::string::npos);
    }
    REQUIRE(env.log(env.helperLog).empty());
}

TEST_CASE("non json dry runs keep plan lines on stdout") {
    const CliEnv env;
    const auto policy = env.runSeparated({"--config",
                                          env.config.string(),
                                          "--root",
                                          env.sysType.string(),
                                          "policy",
                                          "apply",
                                          "--source",
                                          "ac",
                                          "--dry-run"});
    REQUIRE(policy.status == 0);
    REQUIRE(policy.out.find("would set profile performance") != std::string::npos);
    REQUIRE(policy.out.find("would set trickle charge on") != std::string::npos);
    REQUIRE(policy.out.find('{') == std::string::npos);

    const auto charge = env.runSeparated({"--config",
                                          env.config.string(),
                                          "--root",
                                          env.sysType.string(),
                                          "charge",
                                          "set",
                                          "80",
                                          "--dry-run"});
    REQUIRE(charge.status == 0);
    REQUIRE(charge.out.find("would set charge limit 80% on BAT1") != std::string::npos);
    REQUIRE(charge.out.find('{') == std::string::npos);
    REQUIRE(env.log(env.helperLog).empty());

    const auto sysfs = makeGpuSysfs(env.dir.path / "plangpu", "0x10de", true, true, false);
    const auto gpu = env.runSeparated(
        {"--config", env.config.string(), "--root", sysfs.string(), "gpu", "off", "--dry-run"});
    REQUIRE(gpu.status == 0);
    REQUIRE(gpu.out.find("would power off the dGPU (acpi)") != std::string::npos);
    REQUIRE(gpu.out.find('{') == std::string::npos);
    REQUIRE(env.log(env.helperLog).empty());
}

TEST_CASE("gpu dry run names the power and module steps") {
    const CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "drygpu", "0x10de", true, true, false);

    const auto on = env.run(
        {"--config", env.config.string(), "--root", sysfs.string(), "gpu", "on", "--dry-run"});
    REQUIRE(on.has_value());
    REQUIRE(on->status == 0);
    REQUIRE(on->text.find("would power on the dGPU (acpi)") != std::string::npos);
    REQUIRE(on->text.find(env.helper.string()) == std::string::npos);

    const auto load = env.run(
        {"--config", env.config.string(), "--root", sysfs.string(), "gpu", "load", "--dry-run"});
    REQUIRE(load.has_value());
    REQUIRE(load->status == 0);
    REQUIRE(load->text.find("would load the dGPU modules") != std::string::npos);
    REQUIRE(load->text.find(env.helper.string()) == std::string::npos);
}

TEST_CASE("gpu off reports a manual pin") {
    const CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "manualpin", "0x10de", true, true, false);
    writeFile(env.dir.path / "run/laptop-powerctl-gpu.pin", "manual\n", 0600);

    const auto output =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "gpu", "off"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 3);
    REQUIRE(output->text.find("dGPU is pinned; release it with \"laptop-powerctl gpu pin off\"") !=
            std::string::npos);
}

TEST_CASE("gpu off reports a gpu run pin") {
    const CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "runpin", "0x10de", true, true, false);
    writeFile(env.dir.path / "run/laptop-powerctl-gpu.pin", std::to_string(getpid()) + "\n", 0600);

    const auto output =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "gpu", "off"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 3);
    REQUIRE(output->text.find("dGPU is pinned by a running \"gpu run\" command; it is released "
                              "when that command exits") != std::string::npos);
}

TEST_CASE("watch status json reports both states") {
    const CliEnv env;
    const auto stopped = env.run({"watch", "status", "--json"});
    REQUIRE(stopped.has_value());
    REQUIRE(stopped->status == 0);
    REQUIRE(stopped->text.find("{\"running\":false,\"pid\":null}") != std::string::npos);

    {
        const auto lockPath = laptop_powerctl::watchLockPath();
        REQUIRE(lockPath.has_value());
        const auto lock = laptop_powerctl::WatchLock::acquire(*lockPath);
        REQUIRE(lock.has_value());
        const auto running = env.run({"watch", "status", "--json"});
        REQUIRE(running.has_value());
        REQUIRE(running->status == 0);
        REQUIRE(running->text.find(std::format("{{\"running\":true,\"pid\":{}}}", getpid())) !=
                std::string::npos);
    }

    const auto unknown = env.run({"watch", "status", "--bogus"});
    REQUIRE(unknown.has_value());
    REQUIRE(unknown->status == 2);
}

TEST_CASE("cli rejects irrelevant and extra arguments") {
    const CliEnv env;
    const auto reject = [&](std::vector<std::string> arguments) {
        arguments.insert(arguments.begin(), {"--config", env.config.string()});
        const auto output = env.run(arguments);
        REQUIRE(output.has_value());
        REQUIRE(output->status == 2);
    };

    reject({"policy", "show", "--dry-run"});
    const auto show = env.run(
        {"--config", env.config.string(), "policy", "show", "--source", "battery", "--json"});
    REQUIRE(show.has_value());
    REQUIRE(show->status == 0);
    const auto apply = env.run({"--config",
                                env.config.string(),
                                "--root",
                                env.sysType.string(),
                                "policy",
                                "apply",
                                "--source",
                                "battery",
                                "--dry-run",
                                "--json"});
    REQUIRE(apply.has_value());
    REQUIRE(apply->status == 0);

    reject({"config", "path", "--json"});
    reject({"config", "path", "extra"});
    reject({"config", "validate", "--json"});
    reject({"config", "validate", "extra"});
    const auto configShow = env.run({"--config", env.config.string(), "config", "show", "--json"});
    REQUIRE(configShow.has_value());
    REQUIRE(configShow->status == 0);
    REQUIRE(env.run({"config", "path"})->status == 0);
    const auto validate = env.run({"--config", "tests/fixtures/system.conf", "config", "validate"});
    REQUIRE(validate.has_value());
    REQUIRE(validate->status == 0);

    reject({"gpu", "status", "--dry-run"});
    reject({"gpu", "status", "extra"});
    reject({"gpu", "pin", "on", "off"});
    reject({"gpu", "pin", "on", "--json"});
    reject({"gpu", "pin", "on", "--dry-run"});
    reject({"gpu", "pin", "--json"});
    reject({"gpu", "pin"});
    const auto gpuStatus = env.run({"--config",
                                    env.config.string(),
                                    "--root",
                                    env.sysType.string(),
                                    "gpu",
                                    "status",
                                    "--json"});
    REQUIRE(gpuStatus.has_value());
    REQUIRE(gpuStatus->status == 0);
    for (const auto* subcommand : {"on", "off", "load", "unload"}) {
        for (const auto* option : {"--json", "--dry-run"}) {
            const auto output = env.run({"--config",
                                         env.config.string(),
                                         "--root",
                                         env.sysType.string(),
                                         "gpu",
                                         subcommand,
                                         option});
            REQUIRE(output.has_value());
            REQUIRE(output->status == 0);
        }
        const auto both = env.run({"--config",
                                   env.config.string(),
                                   "--root",
                                   env.sysType.string(),
                                   "gpu",
                                   subcommand,
                                   "--dry-run",
                                   "--json"});
        REQUIRE(both.has_value());
        REQUIRE(both->status == 0);
    }
    const auto gpuPin = env.run(
        {"--config", env.config.string(), "--root", env.sysType.string(), "gpu", "pin", "on"});
    REQUIRE(gpuPin.has_value());
    REQUIRE(gpuPin->status == 0);

    reject({"version", "unexpected"});
    REQUIRE(env.run({"version"})->status == 0);
    reject({"help", "status", "unexpected"});
    REQUIRE(env.run({"help", "status"})->status == 0);

    reject({"watch", "--once", "reload"});
    reject({"watch", "reload", "--once"});
    REQUIRE(env.run({"watch", "status"})->status == 0);
}

TEST_CASE("gpu status json reports draw") {
    const CliEnv env;
    const auto bin = env.dir.path / "bin";
    const auto log = env.dir.path / "nvidia.log";
    writeFile(bin / "nvidia-smi",
              std::format("#!/bin/sh\n"
                          "printf '%s\\n' \"$*\" >> \"{}\"\n"
                          "echo 10.0\n",
                          log.string()),
              0755);
    const auto sysfs = makeGpuSysfs(env.dir.path / "draw", "0x10de", true, true, false);

    const auto json = env.run(
        {"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(json.has_value());
    REQUIRE(json->status == 0);
    REQUIRE(json->text.find("\"draw_w\":10.0") != std::string::npos);
    REQUIRE(readFile(log).find("--query-gpu=power.draw") != std::string::npos);

    const auto text =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status"});
    REQUIRE(text.has_value());
    REQUIRE(text->status == 0);
    REQUIRE(text->text.find("power: 10.0 W") != std::string::npos);
}

TEST_CASE("gpu status reports draw off without spawning nvidia-smi") {
    CliEnv env;
    const auto bin = env.dir.path / "bin";
    const auto log = env.dir.path / "nvidia.log";
    writeFile(bin / "nvidia-smi",
              std::format("#!/bin/sh\n"
                          "printf '%s\\n' \"$*\" >> \"{}\"\n"
                          "echo 10.0\n",
                          log.string()),
              0755);
    env.set("LAPTOP_POWERCTL_DEV_ROOT", (env.dir.path / "dev").string());
    const auto sysfs = makeGpuSysfs(env.dir.path / "modoff", "0x10de", true, false, false);
    std::filesystem::create_directories(sysfs / "module");
    writeFile(sysfs / "bus/pci/devices/0000:01:00.0/power_state", "D3cold\n");

    const auto json = env.run(
        {"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(json.has_value());
    REQUIRE(json->status == 0);
    REQUIRE(json->text.find("\"draw_w\":null") != std::string::npos);

    const auto text =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status"});
    REQUIRE(text.has_value());
    REQUIRE(text->status == 0);
    REQUIRE(text->text.find("power: off") != std::string::npos);
    REQUIRE_FALSE(std::filesystem::exists(log));
}

TEST_CASE("gpu status reports draw unknown when powered without a driver") {
    CliEnv env;
    const auto bin = env.dir.path / "bin";
    const auto log = env.dir.path / "nvidia.log";
    writeFile(bin / "nvidia-smi",
              std::format("#!/bin/sh\nprintf '%s\\n' \"$*\" >> \"{}\"\necho 10.0\n", log.string()),
              0755);
    env.set("LAPTOP_POWERCTL_DEV_ROOT", (env.dir.path / "dev").string());
    const auto sysfs = makeGpuSysfs(env.dir.path / "powered", "0x10de", true, false, false);
    std::filesystem::create_directories(sysfs / "module");
    writeFile(sysfs / "bus/pci/devices/0000:01:00.0/power_state", "D0\n");

    const auto text =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status"});
    REQUIRE(text.has_value());
    REQUIRE(text->status == 0);
    REQUIRE(text->text.find("power: unknown") != std::string::npos);
    REQUIRE_FALSE(std::filesystem::exists(log));
}

TEST_CASE("status json reports battery and gpu power draw") {
    const CliEnv env;
    const auto bin = env.dir.path / "bin";
    writeFile(bin / "nvidia-smi", "#!/bin/sh\necho 10.0\n", 0755);
    const auto sysfs = makeGpuSysfs(env.dir.path / "power", "0x10de", true, true, false);
    writeFile(sysfs / "class/power_supply/BATX/type", "Battery\n");
    writeFile(sysfs / "class/power_supply/BATX/power_now", "22500000\n");
    writeFile(sysfs / "class/power_supply/BATX/capacity", "50\n");
    writeFile(sysfs / "class/power_supply/BATX/status", "Discharging\n");

    const auto json =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "status", "--json"});
    REQUIRE(json.has_value());
    REQUIRE(json->status == 0);
    REQUIRE(json->text.find("\"power_w\":22.5") != std::string::npos);
    REQUIRE(json->text.find("\"charging\":false") != std::string::npos);
    REQUIRE(json->text.find("\"cpu_w\":null") != std::string::npos);
    REQUIRE(json->text.find("\"draw_w\":10.0") != std::string::npos);

    const auto text =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "status"});
    REQUIRE(text.has_value());
    REQUIRE(text->status == 0);
    REQUIRE(text->text.find("power: 22.5 W") != std::string::npos);
    REQUIRE(text->text.find("  ├── power: 10.0 W") != std::string::npos);
}

TEST_CASE("status json reports missing power as null") {
    const CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "nopower", "0x10de", true, false, false);

    const auto json =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "status", "--json"});
    REQUIRE(json.has_value());
    REQUIRE(json->status == 0);
    REQUIRE(json->text.find("\"power_w\":null") != std::string::npos);
    REQUIRE(json->text.find("\"draw_w\":null") != std::string::npos);
}

TEST_CASE("gpu status text hides sysfs internals") {
    const CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "runtime", "0x1002", false, false, false);
    writeFile(sysfs / "bus/pci/devices/0000:01:00.0/power/runtime_status", "active\n");

    const auto text =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status"});
    REQUIRE(text.has_value());
    REQUIRE(text->status == 0);
    REQUIRE(text->text.find("runtime:") == std::string::npos);

    const auto json = env.run(
        {"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(json.has_value());
    REQUIRE(json->status == 0);
    REQUIRE(json->text.find("\"runtime\":\"active\"") != std::string::npos);
}

TEST_CASE("gpu status reports stale nvidia nodes") {
    CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "stale", "0x1002", false, false, false);
    const auto dev = env.dir.path / "staledev";
    std::filesystem::create_directories(dev);
    env.set("LAPTOP_POWERCTL_DEV_ROOT", dev.string());

    const auto clean = env.run(
        {"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(clean.has_value());
    REQUIRE(clean->status == 0);
    REQUIRE(clean->text.find("\"stale_nodes\":false") != std::string::npos);
    const auto cleanText =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status"});
    REQUIRE(cleanText.has_value());
    REQUIRE(cleanText->text.find("stale nodes:") == std::string::npos);

    std::filesystem::create_symlink("/dev/zero", dev / "nvidia0");
    const auto stale = env.run(
        {"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(stale.has_value());
    REQUIRE(stale->status == 0);
    REQUIRE(stale->text.find("\"stale_nodes\":true") != std::string::npos);
    const auto staleText =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status"});
    REQUIRE(staleText.has_value());
    REQUIRE(staleText->text.find("stale nodes: 1") != std::string::npos);
}

TEST_CASE("gpu status reports a module stuck in unloading") {
    CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "stuck", "0x10de", true, true, false);
    const auto proc = env.dir.path / "stuckproc";
    writeFile(proc / "modules",
              "nvidia_drm 100 0 nvidia, Unloading 0x0000000000000000\n"
              "nvidia_uvm 100 0 nvidia, Live 0x0000000000000000\n");
    env.set("LAPTOP_POWERCTL_PROC_ROOT", proc.string());

    const auto json = env.run(
        {"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(json.has_value());
    REQUIRE(json->status == 0);
    REQUIRE(json->text.find("\"stuck_module\":\"nvidia_drm\"") != std::string::npos);
    REQUIRE(json->text.find("\"safe_to_off\":false") != std::string::npos);
    REQUIRE(json->text.find("\"reason\":\"stuck\"") != std::string::npos);

    const auto text =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status"});
    REQUIRE(text.has_value());
    REQUIRE(text->status == 0);
    REQUIRE(text->text.find("stuck: yes") != std::string::npos);
    REQUIRE(text->text.find("nvidia_drm: unloading") != std::string::npos);
}

TEST_CASE("gpu status keeps a live module out of the stuck line") {
    CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "live", "0x10de", true, true, false);
    const auto proc = env.dir.path / "liveproc";
    writeFile(proc / "modules", "nvidia_drm 100 0 nvidia, Live 0x0000000000000000\n");
    env.set("LAPTOP_POWERCTL_PROC_ROOT", proc.string());

    const auto json = env.run(
        {"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(json.has_value());
    REQUIRE(json->status == 0);
    REQUIRE(json->text.find("\"stuck_module\":\"\"") != std::string::npos);

    const auto text =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status"});
    REQUIRE(text.has_value());
    REQUIRE(text->status == 0);
    REQUIRE(text->text.find("stuck:") == std::string::npos);
}

TEST_CASE("global options are accepted after the command") {
    CliEnv env;
    const auto status = env.run({"status", "--root", env.sysType.string()});
    REQUIRE(status.has_value());
    REQUIRE(status->status == 0);
    REQUIRE(status->text.find("source:") != std::string::npos);

    const auto sysfs = makeGpuSysfs(env.dir.path / "runroot", "0x1002", false, false, false);
    const auto args = env.dir.path / "args.sh";
    const auto argLog = env.dir.path / "args.log";
    writeFile(args, "#!/bin/sh\nprintf '%s\\n' \"$@\" > \"$ARG_LOG\"\n", 0755);
    env.set("ARG_LOG", argLog.string());
    const auto run = env.run({"--config",
                              env.config.string(),
                              "--root",
                              sysfs.string(),
                              "gpu",
                              "run",
                              "--",
                              args.string(),
                              "--root",
                              "x"});
    REQUIRE(run.has_value());
    REQUIRE(run->status == 0);
    REQUIRE(readFile(argLog) == "--root\nx\n");
}

TEST_CASE("config show lists the hook timeout but not the removed hook commands") {
    const CliEnv env;
    const auto output = env.run({"--config", "tests/fixtures/system.conf", "config", "show"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("HOOK_TIMEOUT = 10") != std::string::npos);
    REQUIRE(output->text.find("HOOK_ON_AC") == std::string::npos);
    REQUIRE(output->text.find("HOOK_ON_BATTERY") == std::string::npos);
}

TEST_CASE("gpu power json prints the state and keeps the exit code") {
    const CliEnv env;
    const auto acpi = makeGpuSysfs(env.dir.path / "jsonon", "0x10de", true, true, false);
    writeFile(acpi / "bus/pci/devices/0000:01:00.0/power_state", "D0\n");
    const auto on =
        env.run({"--config", env.config.string(), "--root", acpi.string(), "gpu", "on", "--json"});
    REQUIRE(on.has_value());
    REQUIRE(on->status == 0);
    REQUIRE(on->text.find("{\"state\":\"loaded\",\"power\":\"d0\",\"method\":\"acpi\"}") !=
            std::string::npos);

    const auto off = env.run({"--config",
                              env.config.string(),
                              "--root",
                              "tests/fixtures/sys_gpu_unloaded",
                              "gpu",
                              "off",
                              "--json"});
    REQUIRE(off.has_value());
    REQUIRE(off->status == 0);
    REQUIRE(off->text.find("{\"state\":\"unloaded\",\"power\":\"d3cold\",\"method\":\"acpi\"}") !=
            std::string::npos);
}

TEST_CASE("policy apply json reports success and failure") {
    const CliEnv env;
    const auto success = env.run({"--config",
                                  env.config.string(),
                                  "--root",
                                  env.sysType.string(),
                                  "policy",
                                  "apply",
                                  "--source",
                                  "battery",
                                  "--json"});
    REQUIRE(success.has_value());
    REQUIRE(success->status == 0);
    REQUIRE(success->text.find("\"source\":\"battery\"") != std::string::npos);
    REQUIRE(success->text.find("\"ok\":true") != std::string::npos);
    REQUIRE(success->text.find("\"gpu\":{\"state\":\"none\"") != std::string::npos);

    const auto config = env.dir.path / "failing.conf";
    writeFile(config, "AC_GPU = off\nGPU_OFF_METHOD = none\n");
    const auto failure = env.run({"--config",
                                  config.string(),
                                  "--root",
                                  "tests/fixtures/sys_gpu_unloaded",
                                  "policy",
                                  "apply",
                                  "--source",
                                  "ac",
                                  "--json"});
    REQUIRE(failure.has_value());
    REQUIRE(failure->status == 1);
    REQUIRE(failure->text.find("\"ok\":false") != std::string::npos);
    REQUIRE(failure->text.find("error: cannot apply the policy") != std::string::npos);
}

TEST_CASE("quiet suppresses warnings while errors still print") {
    const CliEnv env;
    const auto config = env.dir.path / "warn.conf";
    writeFile(config, "AC_GPU = off\nGPU_OFF_METHOD = none\n");

    const auto loud = env.run({"--config",
                               config.string(),
                               "--root",
                               "tests/fixtures/sys_gpu_unloaded",
                               "policy",
                               "apply",
                               "--source",
                               "ac",
                               "--dry-run"});
    REQUIRE(loud.has_value());
    REQUIRE(loud->status == 0);
    REQUIRE(loud->text.find("warn:") != std::string::npos);

    const auto quietRun = env.run({"--config",
                                   config.string(),
                                   "--root",
                                   "tests/fixtures/sys_gpu_unloaded",
                                   "policy",
                                   "apply",
                                   "--source",
                                   "ac",
                                   "--dry-run",
                                   "-q"});
    REQUIRE(quietRun.has_value());
    REQUIRE(quietRun->status == 0);
    REQUIRE(quietRun->text.find("warn:") == std::string::npos);

    const auto error = env.run({"--root", "tests/fixtures/sys_gpu_ambiguous", "status", "-q"});
    REQUIRE(error.has_value());
    REQUIRE(error->status == 1);
    REQUIRE(error->text.find("error:") != std::string::npos);
}

TEST_CASE("quiet keeps the stdout of a no-op gpu off empty") {
    const CliEnv env;
    const auto quietOff = env.runSeparated({"--config",
                                            env.config.string(),
                                            "--root",
                                            "tests/fixtures/sys_gpu_unloaded",
                                            "gpu",
                                            "off",
                                            "-q"});
    REQUIRE(quietOff.status == 0);
    REQUIRE(quietOff.out.empty());

    const auto loudOff = env.runSeparated({"--config",
                                           env.config.string(),
                                           "--root",
                                           "tests/fixtures/sys_gpu_unloaded",
                                           "gpu",
                                           "off"});
    REQUIRE(loudOff.status == 0);
    REQUIRE(loudOff.out.find("dGPU is already off (D3cold)") != std::string::npos);
}

TEST_CASE("quiet keeps read commands and json output") {
    const CliEnv env;
    const auto status = env.run(
        {"--config", env.config.string(), "--root", env.sysType.string(), "gpu", "status", "-q"});
    REQUIRE(status.has_value());
    REQUIRE(status->status == 0);
    REQUIRE(status->text.find("driver:") != std::string::npos);

    const auto json = env.run({"--config",
                               env.config.string(),
                               "--root",
                               "tests/fixtures/sys_gpu_unloaded",
                               "gpu",
                               "off",
                               "-q",
                               "--json"});
    REQUIRE(json.has_value());
    REQUIRE(json->status == 0);
    REQUIRE(json->text.find("\"power\":\"d3cold\"") != std::string::npos);
}

TEST_CASE("quiet suppresses the policy success summary") {
    const CliEnv env;
    const auto loud = env.run({"--config",
                               env.config.string(),
                               "--root",
                               env.sysType.string(),
                               "policy",
                               "apply",
                               "--source",
                               "battery"});
    REQUIRE(loud.has_value());
    REQUIRE(loud->status == 0);
    REQUIRE(loud->text.find("applied:") != std::string::npos);

    const auto quietRun = env.run({"--config",
                                   env.config.string(),
                                   "--root",
                                   env.sysType.string(),
                                   "policy",
                                   "apply",
                                   "--source",
                                   "battery",
                                   "-q"});
    REQUIRE(quietRun.has_value());
    REQUIRE(quietRun->status == 0);
    REQUIRE(quietRun->text.find("applied:") == std::string::npos);
}

TEST_CASE("notification info is hidden without a session bus") {
    requireUserSession();
    CliEnv env;
    env.set("DBUS_SESSION_BUS_ADDRESS", "");
    const auto output = env.run({"--config",
                                 env.config.string(),
                                 "--root",
                                 env.sysType.string(),
                                 "-v",
                                 "policy",
                                 "apply",
                                 "--source",
                                 "battery"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("notification was not shown") == std::string::npos);
    REQUIRE(env.log(env.notifyLog).empty());
}

TEST_CASE("notification info is logged for a real failure") {
    requireUserSession();
    CliEnv env;
    env.set("DBUS_SESSION_BUS_ADDRESS", "unix:path=/tmp/test-bus");
    writeFile(env.dir.path / "bin/notify-send", "#!/bin/sh\nexit 1\n", 0755);
    const auto output = env.run({"--config",
                                 env.config.string(),
                                 "--root",
                                 env.sysType.string(),
                                 "-v",
                                 "policy",
                                 "apply",
                                 "--source",
                                 "battery"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("notification was not shown") != std::string::npos);
}

TEST_CASE("verbose has a short alias") {
    const CliEnv env;
    const auto output = env.run({"--config",
                                 env.config.string(),
                                 "--root",
                                 env.sysType.string(),
                                 "policy",
                                 "apply",
                                 "--source",
                                 "battery",
                                 "-v"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("info:") != std::string::npos);
}

TEST_CASE("gpu off reports an already off gpu without the helper") {
    const CliEnv env;
    const auto output = env.run({"--config",
                                 env.config.string(),
                                 "--root",
                                 "tests/fixtures/sys_gpu_unloaded",
                                 "gpu",
                                 "off"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("dGPU is already off (D3cold)") != std::string::npos);
    REQUIRE(env.log(env.helperLog).empty());
}

TEST_CASE("gpu power and modules are a no-op without a discrete gpu") {
    const CliEnv env;
    for (const auto* subcommand : {"off", "on", "unload", "load"}) {
        const auto output = env.run(
            {"--config", env.config.string(), "--root", env.sysType.string(), "gpu", subcommand});
        REQUIRE(output.has_value());
        REQUIRE(output->status == 0);
        REQUIRE(output->text.find("no discrete GPU") != std::string::npos);
    }
    REQUIRE(env.log(env.helperLog).empty());

    const auto json = env.run(
        {"--config", env.config.string(), "--root", env.sysType.string(), "gpu", "off", "--json"});
    REQUIRE(json.has_value());
    REQUIRE(json->status == 0);
    REQUIRE(json->text.find("\"state\":\"none\"") != std::string::npos);
    REQUIRE(json->text.find("\"vendor\":\"none\"") != std::string::npos);
}

TEST_CASE("gpu pin is a no-op without a discrete gpu") {
    const CliEnv env;
    const auto on = env.run(
        {"--config", env.config.string(), "--root", env.sysType.string(), "gpu", "pin", "on"});
    REQUIRE(on.has_value());
    REQUIRE(on->status == 0);
    REQUIRE(on->text.find("no discrete GPU") != std::string::npos);
    REQUIRE_FALSE(std::filesystem::exists(env.dir.path / "run" / "laptop-powerctl-gpu.pin"));

    const auto off = env.run(
        {"--config", env.config.string(), "--root", env.sysType.string(), "gpu", "pin", "off"});
    REQUIRE(off.has_value());
    REQUIRE(off->status == 0);
    REQUIRE(env.log(env.helperLog).empty());
}

TEST_CASE("gpu pin is a no-op for an unsupported vendor") {
    const CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "intel", "0x8086", false, false, false);
    const auto on =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "gpu", "pin", "on"});
    REQUIRE(on.has_value());
    REQUIRE(on->status == 0);
    REQUIRE(on->text.find("no supported discrete GPU") != std::string::npos);
    REQUIRE_FALSE(std::filesystem::exists(env.dir.path / "run" / "laptop-powerctl-gpu.pin"));

    const auto off =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "gpu", "pin", "off"});
    REQUIRE(off.has_value());
    REQUIRE(off->status == 0);
    REQUIRE(off->text.find("no supported discrete GPU") != std::string::npos);
}

TEST_CASE("gpu pin off reports a removal failure without a supported gpu") {
    const CliEnv env;
    const auto target = env.dir.path / "pin-target";
    writeFile(target, "manual\n", 0600);
    const auto pin = env.dir.path / "run/laptop-powerctl-gpu.pin";
    std::filesystem::create_symlink(target, pin);

    const auto noGpu = env.run(
        {"--config", env.config.string(), "--root", env.sysType.string(), "gpu", "pin", "off"});
    REQUIRE(noGpu.has_value());
    REQUIRE(noGpu->status == 1);
    REQUIRE(noGpu->text.find("cannot update the pin file") != std::string::npos);

    const auto sysfs = makeGpuSysfs(env.dir.path / "intel-pin", "0x8086", false, false, false);
    const auto unsupported =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "gpu", "pin", "off"});
    REQUIRE(unsupported.has_value());
    REQUIRE(unsupported->status == 1);
    REQUIRE(unsupported->text.find("cannot update the pin file") != std::string::npos);
    REQUIRE(readFile(target) == "manual\n");
    REQUIRE(std::filesystem::is_symlink(pin));
}

TEST_CASE("gpu status shows the saved off record and gpu on clears it") {
    CliEnv env;
    const auto sysfs = env.dir.path / "recorded";
    std::filesystem::create_directories(sysfs / "bus/pci/devices");
    std::filesystem::create_directories(sysfs / "class/drm");
    std::filesystem::create_directories(sysfs / "module");
    const auto runDir = env.dir.path / "run";
    const auto record = runDir / "gpu-off";
    writeFile(record,
              "acpi=\\_SB_.PC00.PEG1.PEGP\n"
              "vendor=nvidia\n"
              "pci=0000:01:00.0\n"
              "functions=0000:01:00.0,0000:01:00.1\n",
              0644);

    const auto status = env.run(
        {"--config", env.config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(status.has_value());
    REQUIRE(status->status == 0);
    REQUIRE(status->text.find("\"state\":\"unloaded\"") != std::string::npos);
    REQUIRE(status->text.find("\"vendor\":\"nvidia\"") != std::string::npos);
    REQUIRE(status->text.find("\"method\":\"acpi\"") != std::string::npos);
    REQUIRE(status->text.find("\"power_state\":\"d3cold\"") != std::string::npos);
    REQUIRE(status->text.find("\"acpi_path\":\"\\\\_SB_.PC00.PEG1.PEGP\"") != std::string::npos);
    REQUIRE(status->text.find("\"functions\":[\"0000:01:00.0\",\"0000:01:00.1\"]") !=
            std::string::npos);

    const auto report =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "status", "--json"});
    REQUIRE(report.has_value());
    REQUIRE(report->status == 0);
    REQUIRE(report->text.find("\"gpu\":{\"state\":\"unloaded\",\"power\":\"d3cold\"") !=
            std::string::npos);

    const auto endpoint = sysfs / "bus/pci/devices/0000:01:00.0";
    const auto helper = env.dir.path / "bin/record-helper";
    writeFile(helper,
              std::format("#!/bin/sh\n"
                          "printf '%s\\n' \"$*\" >> \"$FAKE_HELPER_LOG\"\n"
                          "rm -f \"$LAPTOP_POWERCTL_RUN_DIR/gpu-off\"\n"
                          "mkdir -p \"{0}/firmware_node\"\n"
                          "printf '0x10de\\n' > \"{0}/vendor\"\n"
                          "printf '0x030000\\n' > \"{0}/class\"\n"
                          "printf '0\\n' > \"{0}/boot_vga\"\n"
                          "printf 'D0\\n' > \"{0}/power_state\"\n"
                          "printf '\\\\_SB_.PC00.PEG1.PEGP\\n' > \"{0}/firmware_node/path\"\n"
                          "exit 0\n",
                          endpoint.string()),
              0755);
    env.set("LAPTOP_POWERCTL_HELPER", helper.string());
    const auto on =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "gpu", "on"});
    REQUIRE(on.has_value());
    REQUIRE(on->status == 0);
    REQUIRE(on->text.find("dGPU on: D0 (method acpi)") != std::string::npos);
    REQUIRE(env.log(env.helperLog).find("gpu-on") != std::string::npos);
    REQUIRE_FALSE(std::filesystem::exists(record));
}

TEST_CASE("gpu on already on clears a stale off record") {
    CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "staleon", "0x10de", true, true, false);
    writeFile(sysfs / "bus/pci/devices/0000:01:00.0/power_state", "D0\n");
    const auto record = env.dir.path / "run/gpu-off";
    writeFile(record,
              "acpi=\\_SB_.PC00.PEG1.PEGP\n"
              "vendor=nvidia\n"
              "pci=0000:01:00.0\n"
              "functions=0000:01:00.0,0000:01:00.1\n",
              0644);
    const auto helper = env.dir.path / "bin/clear-helper";
    writeFile(helper,
              std::format("#!/bin/sh\n"
                          "printf '%s\\n' \"$*\" >> \"$FAKE_HELPER_LOG\"\n"
                          "if [ \"$1\" = gpu-off-clear ]; then rm -f \"{0}\"; fi\n"
                          "exit 0\n",
                          record.string()),
              0755);
    env.set("LAPTOP_POWERCTL_HELPER", helper.string());

    const auto on =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "gpu", "on"});
    REQUIRE(on.has_value());
    REQUIRE(on->status == 0);
    REQUIRE(on->text.find("dGPU is already on (D0)") != std::string::npos);
    REQUIRE(env.log(env.helperLog).find("gpu-off-clear") != std::string::npos);
    REQUIRE_FALSE(std::filesystem::exists(record));
}

TEST_CASE("gpu on already on warns when the stale record cannot be cleared") {
    CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "staleonfail", "0x10de", true, true, false);
    writeFile(sysfs / "bus/pci/devices/0000:01:00.0/power_state", "D0\n");
    const auto record = env.dir.path / "run/gpu-off";
    writeFile(record, "stale\n", 0644);
    const auto helper = env.dir.path / "bin/failing-helper";
    writeFile(helper,
              "#!/bin/sh\n"
              "printf '%s\\n' \"$*\" >> \"$FAKE_HELPER_LOG\"\n"
              "exit 1\n",
              0755);
    env.set("LAPTOP_POWERCTL_HELPER", helper.string());

    const auto on =
        env.runSeparated({"--config", env.config.string(), "--root", sysfs.string(), "gpu", "on"});
    REQUIRE(on.status == 0);
    REQUIRE(on.out.find("dGPU is already on (D0)") != std::string::npos);
    REQUIRE(on.err.find("cannot clear the gpu off record") != std::string::npos);
    REQUIRE(std::filesystem::exists(record));
}

TEST_CASE("gpu run executes directly without a discrete gpu") {
    const CliEnv env;
    const auto output = env.run({"--config",
                                 env.config.string(),
                                 "--root",
                                 env.sysType.string(),
                                 "gpu",
                                 "run",
                                 "/bin/sh",
                                 "-c",
                                 "exit 7"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 7);
    REQUIRE(env.log(env.helperLog).empty());
}

TEST_CASE("gpu run passes every argument through to the child") {
    const CliEnv env;
    const auto configOption = env.run({"--config",
                                       env.config.string(),
                                       "--root",
                                       env.sysType.string(),
                                       "gpu",
                                       "run",
                                       "/bin/echo",
                                       "--config",
                                       "x"});
    REQUIRE(configOption.has_value());
    REQUIRE(configOption->status == 0);
    REQUIRE(configOption->text == "--config x\n");
    REQUIRE(env.log(env.helperLog).empty());

    const auto separator = env.run({"--config",
                                    env.config.string(),
                                    "--root",
                                    env.sysType.string(),
                                    "gpu",
                                    "run",
                                    "--",
                                    "/bin/echo",
                                    "-v"});
    REQUIRE(separator.has_value());
    REQUIRE(separator->status == 0);
    REQUIRE(separator->text == "-v\n");
    REQUIRE(env.log(env.helperLog).empty());

    const auto alias = env.run({"--config",
                                env.config.string(),
                                "--root",
                                env.sysType.string(),
                                "gpu-run",
                                "/bin/echo",
                                "--root",
                                "x"});
    REQUIRE(alias.has_value());
    REQUIRE(alias->status == 0);
    REQUIRE(alias->text == "--root x\n");
    REQUIRE(env.log(env.helperLog).empty());
}

TEST_CASE("the global separator still ends option parsing") {
    const CliEnv env;
    const auto output = env.run({"--config",
                                 env.config.string(),
                                 "--root",
                                 env.sysType.string(),
                                 "status",
                                 "--",
                                 "--json"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("\"source\":\"ac\"") != std::string::npos);
}

TEST_CASE("policy apply ignores a missing discrete gpu") {
    const CliEnv env;
    const auto config = env.dir.path / "nogpu.conf";
    writeFile(config, "BATTERY_GPU = off\nGPU_OFF_METHOD = acpi\n");

    const auto output = env.run({"--config",
                                 config.string(),
                                 "--root",
                                 env.sysType.string(),
                                 "policy",
                                 "apply",
                                 "--source",
                                 "battery"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("cannot power") == std::string::npos);
    REQUIRE(env.log(env.helperLog).find("gpu-") == std::string::npos);
}

TEST_CASE("status reads cpu power through the helper") {
    const CliEnv env;
    auto sysfs = makeGpuSysfs(env.dir.path / "cpu", "0x10de", true, false, false);
    std::filesystem::create_directories(sysfs / "class/powercap");
    writeFile(env.helper,
              "#!/bin/sh\n"
              "printf '%s\\n' \"$*\" >> \"$FAKE_HELPER_LOG\"\n"
              "echo 6.1\n",
              0755);

    const auto json =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "status", "--json"});
    REQUIRE(json.has_value());
    REQUIRE(json->status == 0);
    REQUIRE(json->text.find("\"cpu_w\":6.1") != std::string::npos);

    const auto text =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "status"});
    REQUIRE(text.has_value());
    REQUIRE(text->status == 0);
    REQUIRE(text->text.find("cpu: 6.1 W") != std::string::npos);
    REQUIRE(env.log(env.helperLog).find("cpu-power") != std::string::npos);
}

TEST_CASE("status omits cpu power when the helper fails") {
    const CliEnv env;
    auto sysfs = makeGpuSysfs(env.dir.path / "cpufail", "0x10de", true, false, false);
    std::filesystem::create_directories(sysfs / "class/powercap");
    writeFile(env.helper, "#!/bin/sh\nexit 1\n", 0755);

    const auto json =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "status", "--json"});
    REQUIRE(json.has_value());
    REQUIRE(json->status == 0);
    REQUIRE(json->text.find("\"cpu_w\":null") != std::string::npos);

    const auto text =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "status"});
    REQUIRE(text.has_value());
    REQUIRE(text->status == 0);
    REQUIRE(text->text.find("cpu:") == std::string::npos);
}

TEST_CASE("status skips the helper without a powercap tree") {
    const CliEnv env;
    const auto output =
        env.run({"--config", env.config.string(), "--root", env.sysType.string(), "status"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("cpu:") == std::string::npos);
    REQUIRE(env.log(env.helperLog).find("cpu-power") == std::string::npos);
}

TEST_CASE("gpu power prints the resulting state") {
    CliEnv env;
    const auto offSysfs = makeGpuSysfs(env.dir.path / "offgpu", "0x10de", true, true, false);
    const auto offPower = offSysfs / "bus/pci/devices/0000:01:00.0/power_state";
    writeFile(offPower, "D0\n");
    const auto offHelper = env.dir.path / "off-helper";
    writeFile(offHelper,
              std::string{"#!/bin/sh\n"} +
                  "printf '%s\\n' \"$*\" >> \"$FAKE_HELPER_LOG\"\n"
                  "printf 'D3cold\\n' > \"" +
                  offPower.string() +
                  "\"\n"
                  "exit 0\n",
              0755);
    env.set("LAPTOP_POWERCTL_HELPER", offHelper.string());
    const auto off =
        env.run({"--config", env.config.string(), "--root", offSysfs.string(), "gpu", "off"});
    REQUIRE(off.has_value());
    REQUIRE(off->status == 0);
    REQUIRE(off->text.find("dGPU off: D3cold (method acpi)") != std::string::npos);
    REQUIRE(env.log(env.helperLog).find("gpu-off") != std::string::npos);

    const auto onSysfs = makeGpuSysfs(env.dir.path / "ongpu", "0x10de", true, true, false);
    const auto onPower = onSysfs / "bus/pci/devices/0000:01:00.0/power_state";
    writeFile(onPower, "D3cold\n");
    const auto onHelper = env.dir.path / "on-helper";
    writeFile(onHelper,
              std::string{"#!/bin/sh\n"} +
                  "printf '%s\\n' \"$*\" >> \"$FAKE_HELPER_LOG\"\n"
                  "printf 'D0\\n' > \"" +
                  onPower.string() +
                  "\"\n"
                  "exit 0\n",
              0755);
    env.set("LAPTOP_POWERCTL_HELPER", onHelper.string());
    const auto on =
        env.run({"--config", env.config.string(), "--root", onSysfs.string(), "gpu", "on"});
    REQUIRE(on.has_value());
    REQUIRE(on->status == 0);
    REQUIRE(on->text.find("dGPU on: D0 (method acpi)") != std::string::npos);
    REQUIRE(env.log(env.helperLog).find("gpu-on") != std::string::npos);
}

TEST_CASE("gpu modules print the resulting state and skip no-ops") {
    CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "modules", "0x10de", false, false, false);
    const auto config = env.dir.path / "modules.conf";
    writeFile(config, "GPU_OFF_METHOD = runtime-pm\n");
    const auto helper = env.dir.path / "module-helper";
    writeFile(helper,
              std::string{"#!/bin/sh\n"} +
                  "printf '%s\\n' \"$*\" >> \"$FAKE_HELPER_LOG\"\n"
                  "case \"$1\" in\n"
                  "  gpu-load) mkdir -p \"" +
                  sysfs.string() +
                  "/module/nvidia_drm\" ;;\n"
                  "  gpu-unload) rm -rf \"" +
                  sysfs.string() +
                  "/module/nvidia_drm\" ;;\n"
                  "esac\n"
                  "exit 0\n",
              0755);
    env.set("LAPTOP_POWERCTL_HELPER", helper.string());

    const auto load =
        env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", "load"});
    REQUIRE(load.has_value());
    REQUIRE(load->status == 0);
    REQUIRE(load->text.find("modules loaded") != std::string::npos);
    const auto afterLoad = env.log(env.helperLog);
    REQUIRE(afterLoad.find("gpu-load") != std::string::npos);

    const auto loadAgain =
        env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", "load"});
    REQUIRE(loadAgain.has_value());
    REQUIRE(loadAgain->status == 0);
    REQUIRE(loadAgain->text.find("modules already loaded") != std::string::npos);
    REQUIRE(env.log(env.helperLog) == afterLoad);

    const auto unload =
        env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", "unload"});
    REQUIRE(unload.has_value());
    REQUIRE(unload->status == 0);
    REQUIRE(unload->text.find("modules unloaded") != std::string::npos);
    const auto afterUnload = env.log(env.helperLog);
    REQUIRE(afterUnload.find("gpu-unload") != std::string::npos);

    const auto unloadAgain =
        env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", "unload"});
    REQUIRE(unloadAgain.has_value());
    REQUIRE(unloadAgain->status == 0);
    REQUIRE(unloadAgain->text.find("modules already unloaded") != std::string::npos);
    REQUIRE(env.log(env.helperLog) == afterUnload);
}

TEST_CASE("gpu power and module commands use the configured method") {
    const CliEnv env;
    const auto acpi = makeGpuSysfs(env.dir.path / "acpi", "0x10de", true, true, false);
    const bool holders = hasGpuHolders(env, env.config, acpi);

    const auto off = env.run(
        {"--config", env.config.string(), "--root", acpi.string(), "gpu", "off", "--dry-run"});
    REQUIRE(off.has_value());
    if (holders) {
        REQUIRE(off->status == 3);
    } else {
        REQUIRE(off->status == 0);
        REQUIRE(off->text.find("would power off the dGPU (acpi)") != std::string::npos);
        REQUIRE(off->text.find(env.helper.string()) == std::string::npos);
    }

    const auto unload =
        env.run({"--config", env.config.string(), "--root", acpi.string(), "gpu", "unload"});
    REQUIRE(unload.has_value());
    REQUIRE(unload->status == (holders ? 3 : 0));

    if (!holders) {
        const auto on = env.run(
            {"--config", env.config.string(), "--root", acpi.string(), "gpu", "on", "--dry-run"});
        REQUIRE(on.has_value());
        REQUIRE(on->status == 0);
        REQUIRE(on->text.find("would power on the dGPU (acpi)") != std::string::npos);
        REQUIRE(on->text.find(env.helper.string()) == std::string::npos);

        const auto applied =
            env.run({"--config", env.config.string(), "--root", acpi.string(), "gpu", "off"});
        REQUIRE(applied.has_value());
        REQUIRE(applied->status == 0);
        REQUIRE(env.log(env.helperLog).find("gpu-off") != std::string::npos);
    }

    const auto load =
        env.run({"--config", env.config.string(), "--root", acpi.string(), "gpu", "load"});
    REQUIRE(load.has_value());
    REQUIRE(load->status == 0);
    REQUIRE(load->text.find("modules already loaded") != std::string::npos);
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
        REQUIRE(off->text.find("would power off the dGPU (runtime-pm)") != std::string::npos);
    }

    const auto on =
        env.run({"--config", runtime.string(), "--root", sysfs.string(), "gpu", "on", "--dry-run"});
    REQUIRE(on.has_value());
    REQUIRE(on->status == 0);
    REQUIRE(on->text.find("would power on the dGPU (runtime-pm)") != std::string::npos);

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

TEST_CASE("gpu modules are a no-op on amd") {
    const CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "amdmods", "0x1002", false, false, false);
    const auto config = env.dir.path / "amdmods.conf";
    writeFile(config, "GPU_OFF_METHOD = runtime-pm\n");

    for (const auto* subcommand : {"load", "unload"}) {
        const auto text =
            env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", subcommand});
        REQUIRE(text.has_value());
        REQUIRE(text->status == 0);
        REQUIRE(text->text.find("gpu load and gpu unload manage NVIDIA modules only") !=
                std::string::npos);
    }
    REQUIRE(env.log(env.helperLog).empty());

    const auto json =
        env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", "load", "--json"});
    const auto status =
        env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(json.has_value());
    REQUIRE(json->status == 0);
    REQUIRE(status.has_value());
    REQUIRE(status->status == 0);
    REQUIRE(json->text == status->text);
    REQUIRE(env.log(env.helperLog).empty());
}

TEST_CASE("gpu off fails when runtime pm does not suspend the device") {
    const CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "stuck", "0x1002", false, false, false);
    writeFile(sysfs / "bus/pci/devices/0000:01:00.0/power_state", "D0\n");
    const auto runtime = env.dir.path / "stuck.conf";
    writeFile(runtime, "GPU_OFF_METHOD = runtime-pm\n");

    const auto off =
        env.run({"--config", runtime.string(), "--root", sysfs.string(), "gpu", "off"});
    REQUIRE(off.has_value());
    REQUIRE(off->status == 1);
    REQUIRE(off->text.find("dGPU off:") == std::string::npos);
    REQUIRE(off->text.find("cannot power off the dGPU") != std::string::npos);
    REQUIRE(env.log(env.helperLog).find("gpu-pm auto") != std::string::npos);
}

TEST_CASE("gpu off refuses the already off shortcut when no method resolves") {
    const CliEnv env;
    const auto config = env.dir.path / "none.conf";
    writeFile(config, "GPU_OFF_METHOD = none\n");
    const auto off = env.run(
        {"--config", config.string(), "--root", "tests/fixtures/sys_gpu_unloaded", "gpu", "off"});
    REQUIRE(off.has_value());
    REQUIRE(off->status == 1);
    REQUIRE(off->text.find("dGPU is already off") == std::string::npos);
    REQUIRE(env.log(env.helperLog).empty());
}

TEST_CASE("gpu off does not skip the pin check for an already off gpu") {
    const CliEnv env;
    const auto pin = env.dir.path / "run" / "laptop-powerctl-gpu.pin";
    writeFile(pin, "manual\n", 0600);
    const auto off = env.run({"--config",
                              env.config.string(),
                              "--root",
                              "tests/fixtures/sys_gpu_unloaded",
                              "gpu",
                              "off"});
    REQUIRE(off.has_value());
    REQUIRE(off->status == 3);
    REQUIRE(off->text.find("dGPU is already off") == std::string::npos);
    REQUIRE(env.log(env.helperLog).empty());
    REQUIRE(readFile(pin) == "manual\n");
}

TEST_CASE("gpu off refuses the already off shortcut when acpi is invalid on amd") {
    const CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "amd-acpi-off", "0x1002", true, false, false);
    writeFile(sysfs / "bus/pci/devices/0000:01:00.0/power_state", "D3cold\n");
    std::filesystem::create_directories(sysfs / "module");
    const auto config = env.dir.path / "amd-acpi.conf";
    writeFile(config, "GPU_OFF_METHOD = acpi\n");
    const auto off = env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", "off"});
    REQUIRE(off.has_value());
    REQUIRE(off->status == 1);
    REQUIRE(off->text.find("dGPU is already off") == std::string::npos);
    REQUIRE(env.log(env.helperLog).empty());
}

TEST_CASE("gpu off trusts the power state under runtime pm") {
    const CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "suspended", "0x1002", false, false, false);
    writeFile(sysfs / "bus/pci/devices/0000:01:00.0/power_state", "D3cold\n");
    const auto runtime = env.dir.path / "suspended.conf";
    writeFile(runtime, "GPU_OFF_METHOD = runtime-pm\n");

    const auto off =
        env.run({"--config", runtime.string(), "--root", sysfs.string(), "gpu", "off"});
    REQUIRE(off.has_value());
    REQUIRE(off->status == 0);
    REQUIRE(off->text.find("dGPU is already off (D3cold)") != std::string::npos);
    REQUIRE(env.log(env.helperLog).empty());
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

TEST_CASE("policy apply refuses an unknown power source") {
    const CliEnv env;
    const auto apply = env.run(
        {"--root", "tests/fixtures/empty", "policy", "apply", "--source", "auto", "--dry-run"});
    REQUIRE(apply.has_value());
    REQUIRE(apply->status == 1);
    REQUIRE(apply->text.find("cannot determine the power source") != std::string::npos);

    const auto show =
        env.run({"--root", "tests/fixtures/empty", "policy", "show", "--source", "auto"});
    REQUIRE(show.has_value());
    REQUIRE(show->status == 0);
    REQUIRE(show->text.find("source: unknown") != std::string::npos);
}

TEST_CASE("gpu off rejects the acpi method on amd") {
    const CliEnv env;
    const auto sysfs = makeGpuSysfs(env.dir.path / "amdacpi", "0x1002", true, false, false);
    const auto config = env.dir.path / "amdacpi.conf";
    writeFile(config, "GPU_OFF_METHOD = acpi\n");

    const auto off =
        env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", "off", "--dry-run"});
    REQUIRE(off.has_value());
    REQUIRE(off->status == 1);
    REQUIRE(env.log(env.helperLog).empty());

    const auto status =
        env.run({"--config", config.string(), "--root", sysfs.string(), "gpu", "status", "--json"});
    REQUIRE(status.has_value());
    REQUIRE(status->status == 0);
    REQUIRE(status->text.find("\"safe_to_off\":false") != std::string::npos);
    REQUIRE(status->text.find("\"reason\":\"acpi-unsupported\"") != std::string::npos);
}

TEST_CASE("an explicit config layer must be a readable file") {
    const CliEnv env;
    const auto missing = env.dir.path / "missing.conf";
    const auto output = env.run({"--config", missing.string(), "config", "show"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 1);
    REQUIRE(output->text.find(std::format("cannot read the configuration layer \"{}\"",
                                          missing.string())) != std::string::npos);

    const auto empty = env.run({"--config", "", "config", "show"});
    REQUIRE(empty.has_value());
    REQUIRE(empty->status == 1);
    REQUIRE(empty->text.find("cannot read the configuration layer \"\"") != std::string::npos);

    const auto valid = env.run({"--config", env.config.string(), "config", "show"});
    REQUIRE(valid.has_value());
    REQUIRE(valid->status == 0);
    REQUIRE(valid->text.find("AC_PROFILE = performance") != std::string::npos);
}

TEST_CASE("gpu status reports a missing method") {
    CliEnv env;
    env.set("LAPTOP_POWERCTL_PROC_ROOT", "tests/fixtures/proc_empty");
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
    REQUIRE(boundStatus->text.find("\"safe_to_off\":true") != std::string::npos);
    REQUIRE(boundStatus->text.find("\"reason\":\"\"") != std::string::npos);

    const auto acpiBound = makeGpuSysfs(env.dir.path / "acpibound", "0x10de", true, false, true);
    const auto acpiRuntime = env.dir.path / "acpi-runtime.conf";
    writeFile(acpiRuntime, "GPU_OFF_METHOD = acpi\n");
    const auto acpiStatus = env.run({"--config",
                                     acpiRuntime.string(),
                                     "--root",
                                     acpiBound.string(),
                                     "gpu",
                                     "status",
                                     "--json"});
    REQUIRE(acpiStatus.has_value());
    REQUIRE(acpiStatus->status == 0);
    REQUIRE(acpiStatus->text.find("\"method\":\"acpi\"") != std::string::npos);
    REQUIRE(acpiStatus->text.find("\"safe_to_off\":false") != std::string::npos);
    REQUIRE(acpiStatus->text.find("\"reason\":\"driver-bound\"") != std::string::npos);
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
    REQUIRE(output->text.find("\"gpu\":{\"state\":\"none\"") != std::string::npos);
}

TEST_CASE("watch once applies the policy and status has no daemon") {
    requireUserSession();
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

TEST_CASE("charge prints the battery and the conservation mode") {
    const CliEnv env;
    const auto text =
        env.run({"--config", env.config.string(), "--root", env.sysType.string(), "charge"});
    REQUIRE(text.has_value());
    REQUIRE(text->status == 0);
    REQUIRE(text->text.find("device: BAT1") != std::string::npos);
    REQUIRE(text->text.find("limit: 100%") != std::string::npos);
    REQUIRE(text->text.find("start: 95%") != std::string::npos);
    REQUIRE(text->text.find("conservation: off") != std::string::npos);

    const auto shown = env.run(
        {"--config", env.config.string(), "--root", env.sysType.string(), "charge", "show"});
    REQUIRE(shown.has_value());
    REQUIRE(shown->status == 0);
    REQUIRE(shown->text.find("limit: 100%") != std::string::npos);
}

TEST_CASE("charge json prints the stable keys") {
    const CliEnv env;
    const auto shown = env.run(
        {"--config", env.config.string(), "--root", env.sysType.string(), "charge", "--json"});
    REQUIRE(shown.has_value());
    REQUIRE(shown->status == 0);
    REQUIRE(shown->text.find("{\"device\":\"BAT1\",\"limit\":100,\"start\":95,"
                             "\"conservation\":false,"
                             "\"conservation_device\":\"VPC2004:00\"}") != std::string::npos);
}

TEST_CASE("charge works on a machine with only the conservation mode") {
    const CliEnv env;
    const auto sysfs = env.dir.path / "conservation-only";
    writeFile(sysfs / "class/power_supply/BAT0/type", "Battery\n");
    writeFile(sysfs / "bus/platform/devices/VPC2004:00/conservation_mode", "0\n");

    const auto text = env.run({"--root", sysfs.string(), "charge"});
    REQUIRE(text.has_value());
    REQUIRE(text->status == 0);
    REQUIRE(text->text.find("device: BAT0") != std::string::npos);
    REQUIRE(text->text.find("limit: not supported") != std::string::npos);
    REQUIRE(text->text.find("start:") == std::string::npos);
    REQUIRE(text->text.find("conservation: off") != std::string::npos);

    const auto json = env.run({"--root", sysfs.string(), "charge", "--json"});
    REQUIRE(json.has_value());
    REQUIRE(json->status == 0);
    REQUIRE(json->text.find("{\"device\":\"BAT0\",\"limit\":null,\"start\":null,"
                            "\"conservation\":false,"
                            "\"conservation_device\":\"VPC2004:00\"}") != std::string::npos);
}

TEST_CASE("charge shows the battery without a conservation device") {
    const CliEnv env;
    const auto sysfs = env.dir.path / "threshold-only";
    writeFile(sysfs / "class/power_supply/BAT0/type", "Battery\n");
    writeFile(sysfs / "class/power_supply/BAT0/charge_control_end_threshold", "80\n");

    const auto text = env.run({"--root", sysfs.string(), "charge"});
    REQUIRE(text.has_value());
    REQUIRE(text->status == 0);
    REQUIRE(text->text.find("limit: 80%") != std::string::npos);
    REQUIRE(text->text.find("conservation:") == std::string::npos);

    const auto json = env.run({"--root", sysfs.string(), "charge", "--json"});
    REQUIRE(json.has_value());
    REQUIRE(json->status == 0);
    REQUIRE(json->text.find("\"conservation\":null") != std::string::npos);
    REQUIRE(json->text.find("\"conservation_device\":null") != std::string::npos);
}

TEST_CASE("charge fails without a battery") {
    const CliEnv env;
    const auto output = env.run({"--root", "tests/fixtures/sys_gpu_unloaded", "charge"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 1);
    REQUIRE(output->text.find("cannot read the charge limit") != std::string::npos);
}

TEST_CASE("charge set writes through the helper") {
    const CliEnv env;
    const auto output = env.run(
        {"--config", env.config.string(), "--root", env.sysType.string(), "charge", "set", "65"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("charge limit: 100%") != std::string::npos);
    REQUIRE(env.log(env.helperLog).find("charge-set BAT1 65") != std::string::npos);
}

TEST_CASE("charge set json reports the actual readback") {
    const CliEnv env;
    const auto output = env.run({"--config",
                                 env.config.string(),
                                 "--root",
                                 env.sysType.string(),
                                 "charge",
                                 "set",
                                 "65",
                                 "--json"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("{\"device\":\"BAT1\",\"limit\":100,\"start\":95,"
                              "\"conservation\":false,"
                              "\"conservation_device\":\"VPC2004:00\"}") != std::string::npos);
    REQUIRE(env.log(env.helperLog).find("charge-set BAT1 65") != std::string::npos);
}

TEST_CASE("charge set on writes the conservation mode") {
    const CliEnv env;
    const auto output = env.run(
        {"--config", env.config.string(), "--root", env.sysType.string(), "charge", "set", "on"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("conservation: off") != std::string::npos);
    REQUIRE(env.log(env.helperLog).find("conservation-set VPC2004:00 on") != std::string::npos);

    const auto off = env.run(
        {"--config", env.config.string(), "--root", env.sysType.string(), "charge", "set", "off"});
    REQUIRE(off.has_value());
    REQUIRE(off->status == 0);
    REQUIRE(off->text.find("conservation: off") != std::string::npos);
    REQUIRE(env.log(env.helperLog).find("conservation-set VPC2004:00 off") != std::string::npos);
}

TEST_CASE("charge set on json reports the stable keys") {
    const CliEnv env;
    const auto output = env.run({"--config",
                                 env.config.string(),
                                 "--root",
                                 env.sysType.string(),
                                 "charge",
                                 "set",
                                 "on",
                                 "--json"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("{\"device\":\"BAT1\",\"limit\":100,\"start\":95,"
                              "\"conservation\":false,"
                              "\"conservation_device\":\"VPC2004:00\"}") != std::string::npos);
    REQUIRE(env.log(env.helperLog).find("conservation-set VPC2004:00 on") != std::string::npos);
}

TEST_CASE("charge set reports the state written by a real helper") {
    CliEnv env;
    const auto sysfs = env.dir.path / "charge-write";
    writeFile(sysfs / "class/power_supply/BAT1/type", "Battery\n");
    writeFile(sysfs / "class/power_supply/BAT1/charge_control_end_threshold", "100\n");
    writeFile(sysfs / "class/power_supply/BAT1/charge_control_start_threshold", "95\n");
    writeFile(sysfs / "bus/platform/devices/VPC2004:00/conservation_mode", "0\n");
    const auto helper = env.dir.path / "bin/write-helper";
    writeFile(helper,
              std::format("#!/bin/sh\n"
                          "printf '%s\\n' \"$*\" >> \"$FAKE_HELPER_LOG\"\n"
                          "case \"$1\" in\n"
                          "  charge-set) printf '%s' \"$3\" > "
                          "\"{}/class/power_supply/$2/charge_control_end_threshold\" ;;\n"
                          "  conservation-set)\n"
                          "    if [ \"$3\" = on ]; then printf '1'; else printf '0'; fi > "
                          "\"{}/bus/platform/devices/$2/conservation_mode\" ;;\n"
                          "esac\n"
                          "exit 0\n",
                          sysfs.string(),
                          sysfs.string()),
              0755);
    env.set("LAPTOP_POWERCTL_HELPER", helper.string());

    const auto percent = env.run({"--config",
                                  env.config.string(),
                                  "--root",
                                  sysfs.string(),
                                  "charge",
                                  "set",
                                  "65",
                                  "--json"});
    REQUIRE(percent.has_value());
    REQUIRE(percent->status == 0);
    REQUIRE(percent->text.find("\"limit\":65") != std::string::npos);
    REQUIRE(env.log(env.helperLog).find("charge-set BAT1 65") != std::string::npos);

    const auto text =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "charge", "set", "70"});
    REQUIRE(text.has_value());
    REQUIRE(text->status == 0);
    REQUIRE(text->text.find("charge limit: 70%") != std::string::npos);
    REQUIRE(env.log(env.helperLog).find("charge-set BAT1 70") != std::string::npos);

    const auto conservation = env.run({"--config",
                                       env.config.string(),
                                       "--root",
                                       sysfs.string(),
                                       "charge",
                                       "set",
                                       "on",
                                       "--json"});
    REQUIRE(conservation.has_value());
    REQUIRE(conservation->status == 0);
    REQUIRE(conservation->text.find("\"conservation\":true") != std::string::npos);

    const auto conservationOff = env.run(
        {"--config", env.config.string(), "--root", sysfs.string(), "charge", "set", "off"});
    REQUIRE(conservationOff.has_value());
    REQUIRE(conservationOff->status == 0);
    REQUIRE(conservationOff->text.find("conservation: off") != std::string::npos);
    REQUIRE(env.log(env.helperLog).find("conservation-set VPC2004:00 off") != std::string::npos);
}

TEST_CASE("charge set falls back to the requested value without readback") {
    CliEnv env;
    const auto sysfs = env.dir.path / "charge-fallback";
    const auto threshold = sysfs / "class/power_supply/BAT1/charge_control_end_threshold";
    const auto conservationFile = sysfs / "bus/platform/devices/VPC2004:00/conservation_mode";
    writeFile(sysfs / "class/power_supply/BAT1/type", "Battery\n");
    writeFile(threshold, "100\n");
    writeFile(conservationFile, "0\n");
    const auto helper = env.dir.path / "bin/remove-helper";
    writeFile(helper,
              std::format("#!/bin/sh\n"
                          "case \"$1\" in\n"
                          "  charge-set) rm -f \"{}\" ;;\n"
                          "  conservation-set) rm -f \"{}\" ;;\n"
                          "esac\n"
                          "exit 0\n",
                          threshold.string(),
                          conservationFile.string()),
              0755);
    env.set("LAPTOP_POWERCTL_HELPER", helper.string());

    const auto text =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "charge", "set", "65"});
    REQUIRE(text.has_value());
    REQUIRE(text->status == 0);
    REQUIRE(text->text.find("charge limit: 65%") != std::string::npos);

    writeFile(threshold, "100\n");
    const auto json = env.run({"--config",
                               env.config.string(),
                               "--root",
                               sysfs.string(),
                               "charge",
                               "set",
                               "66",
                               "--json"});
    REQUIRE(json.has_value());
    REQUIRE(json->status == 0);
    REQUIRE(json->text.find("\"limit\":66") != std::string::npos);

    const auto conservation =
        env.run({"--config", env.config.string(), "--root", sysfs.string(), "charge", "set", "on"});
    REQUIRE(conservation.has_value());
    REQUIRE(conservation->status == 0);
    REQUIRE(conservation->text.find("conservation: on") != std::string::npos);

    writeFile(conservationFile, "0\n");
    const auto conservationJson = env.run({"--config",
                                           env.config.string(),
                                           "--root",
                                           sysfs.string(),
                                           "charge",
                                           "set",
                                           "on",
                                           "--json"});
    REQUIRE(conservationJson.has_value());
    REQUIRE(conservationJson->status == 0);
    REQUIRE(conservationJson->text.find("\"conservation\":true") != std::string::npos);
}

TEST_CASE("charge set on dry run calls nothing") {
    const CliEnv env;
    const auto output = env.run({"--config",
                                 env.config.string(),
                                 "--root",
                                 env.sysType.string(),
                                 "charge",
                                 "set",
                                 "on",
                                 "--dry-run"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("would set conservation mode on") != std::string::npos);
    REQUIRE(env.log(env.helperLog).empty());
}

TEST_CASE("charge set on fails without a conservation device") {
    const CliEnv env;
    const auto sysfs = env.dir.path / "no-conservation";
    writeFile(sysfs / "class/power_supply/BAT0/type", "Battery\n");
    const auto output = env.run({"--root", sysfs.string(), "charge", "set", "on"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 1);
    REQUIRE(output->text.find("no conservation mode") != std::string::npos);
    REQUIRE(env.log(env.helperLog).empty());
}

TEST_CASE("charge set percent fails without a threshold") {
    const CliEnv env;
    const auto sysfs = env.dir.path / "no-threshold";
    writeFile(sysfs / "class/power_supply/BAT0/type", "Battery\n");
    writeFile(sysfs / "bus/platform/devices/VPC2004:00/conservation_mode", "0\n");
    const auto output = env.run({"--root", sysfs.string(), "charge", "set", "80"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 1);
    REQUIRE(output->text.find("no charge threshold") != std::string::npos);
    REQUIRE(env.log(env.helperLog).empty());
}

TEST_CASE("charge set dry run calls nothing") {
    const CliEnv env;
    const auto output = env.run({"--config",
                                 env.config.string(),
                                 "--root",
                                 env.sysType.string(),
                                 "charge",
                                 "set",
                                 "65",
                                 "--dry-run"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("would set charge limit 65% on BAT1") != std::string::npos);
    REQUIRE(env.log(env.helperLog).empty());
}

TEST_CASE("charge set rejects an out of range percent") {
    const CliEnv env;
    for (const auto* value : {"0", "101", "half"}) {
        const auto output = env.run({"--config",
                                     env.config.string(),
                                     "--root",
                                     env.sysType.string(),
                                     "charge",
                                     "set",
                                     value});
        REQUIRE(output.has_value());
        REQUIRE(output->status == 2);
    }
    REQUIRE(env.log(env.helperLog).empty());
}

TEST_CASE("policy apply applies the charge limit") {
    const CliEnv env;
    const auto config = env.dir.path / "charge.conf";
    writeFile(config, "CHARGE_LIMIT = 80\n");
    const auto output = env.run({"--config",
                                 config.string(),
                                 "--root",
                                 env.sysType.string(),
                                 "policy",
                                 "apply",
                                 "--source",
                                 "battery"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(env.log(env.helperLog).find("charge-set BAT1 80") != std::string::npos);
}

TEST_CASE("policy apply clears usb autosuspend state only when present") {
    const CliEnv env;
    const auto config = env.dir.path / "usb-clear.conf";
    writeFile(config, "USB_AUTOSUSPEND = 0\n");

    const auto first = env.run({"--config",
                                config.string(),
                                "--root",
                                "tests/fixtures/empty",
                                "policy",
                                "apply",
                                "--source",
                                "ac"});
    REQUIRE(first.has_value());
    REQUIRE(first->status == 0);
    REQUIRE(env.log(env.helperLog).find("usb-autosuspend-clear") == std::string::npos);

    writeFile(env.dir.path / "run" / "usb-autosuspend", "auto");
    const auto second = env.run({"--config",
                                 config.string(),
                                 "--root",
                                 "tests/fixtures/empty",
                                 "policy",
                                 "apply",
                                 "--source",
                                 "ac"});
    REQUIRE(second.has_value());
    REQUIRE(second->status == 0);
    REQUIRE(env.log(env.helperLog).find("usb-autosuspend-clear") != std::string::npos);
}

TEST_CASE("config show lists the battery care keys") {
    const CliEnv env;
    const auto output = env.run({"--config", env.config.string(), "config", "show"});
    REQUIRE(output.has_value());
    REQUIRE(output->status == 0);
    REQUIRE(output->text.find("CHARGE_LIMIT = keep") != std::string::npos);
    REQUIRE(output->text.find("CONSERVATION_MODE = auto") != std::string::npos);
}

TEST_CASE("help and completions name the charge command") {
    const CliEnv env;
    const auto help = env.run({"help"});
    REQUIRE(help.has_value());
    REQUIRE(help->status == 0);
    REQUIRE(help->text.find("charge [--json]") != std::string::npos);
    REQUIRE(help->text.find("charge set <percent|on|off>") != std::string::npos);

    const auto zsh = env.run({"completion", "zsh"});
    REQUIRE(zsh.has_value());
    REQUIRE(zsh->status == 0);
    REQUIRE(zsh->text.find("_laptop_powerctl_charge") != std::string::npos);

    const auto bash = env.run({"completion", "bash"});
    REQUIRE(bash.has_value());
    REQUIRE(bash->status == 0);
    REQUIRE(bash->text.find("charge)") != std::string::npos);

    const auto fish = env.run({"completion", "fish"});
    REQUIRE(fish.has_value());
    REQUIRE(fish->status == 0);
    REQUIRE(fish->text.find("-a charge") != std::string::npos);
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
