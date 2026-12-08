#include <catch2/catch_test_macros.hpp>

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include "laptop-powerctl/exec.hpp"
#include "laptop-powerctl/pm.hpp"

namespace {

const std::filesystem::path FIXTURES{"tests/fixtures"};

laptop_powerctl::GpuPaths fixturePaths(std::string_view sysfs, std::string_view proc) {
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = FIXTURES / sysfs;
    paths.procRoot = FIXTURES / proc;
    paths.pinPath = std::filesystem::temp_directory_path() /
                    ("laptop-powerctl-helper-none-" + std::to_string(getpid()) + ".pin");
    paths.helperPath = "/bin/true";
    return paths;
}

std::string readText(const std::filesystem::path& path) {
    std::ifstream file{path, std::ios::binary};
    return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

void writeText(const std::filesystem::path& path, std::string_view text) {
    std::ofstream file{path, std::ios::binary | std::ios::trunc};
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
}

std::filesystem::path makeTempDir(std::string_view prefix) {
    const auto pattern =
        (std::filesystem::temp_directory_path() / (std::string{prefix} + "-XXXXXX")).string();
    std::vector<char> buffer(pattern.begin(), pattern.end());
    buffer.push_back('\0');
    const char* created = mkdtemp(buffer.data());
    if (created == nullptr)
        throw std::runtime_error("mkdtemp failed");
    return std::filesystem::path{created};
}

struct TempDir {
    std::filesystem::path path;

    TempDir() : path{makeTempDir("laptop-powerctl-helper-test")} {
    }

    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

void writeScript(const std::filesystem::path& path, std::string_view body) {
    std::filesystem::create_directories(path.parent_path());
    writeText(path, body);
    std::filesystem::permissions(path, std::filesystem::perms::owner_all);
}

struct SavedFile {
    std::filesystem::path path;
    std::string original;

    SavedFile(std::filesystem::path target, std::string_view initial)
        : path{std::move(target)}, original{readText(path)} {
        writeText(path, initial);
    }

    ~SavedFile() {
        writeText(path, original);
    }

    SavedFile(const SavedFile&) = delete;
    SavedFile& operator=(const SavedFile&) = delete;
};

struct RemovedPath {
    std::filesystem::path path;

    ~RemovedPath() {
        std::error_code error;
        std::filesystem::remove(path, error);
    }
};

bool waitForText(const std::filesystem::path& path,
                 std::string_view needle,
                 const std::stop_token& token) {
    for (int attempt = 0; attempt < 600; ++attempt) {
        if (readText(path).contains(needle))
            return true;
        if (token.stop_requested())
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    return false;
}

}

TEST_CASE("helper keeps an already powered-off gpu untouched") {
    const auto paths = fixturePaths("sys_gpu_unloaded", "proc_acpi");
    const auto call = FIXTURES / "proc_acpi/acpi/call";
    const SavedFile file{call, "0x0\n"};

    REQUIRE(laptop_powerctl::helperGpuOff(paths).has_value());
    REQUIRE(readText(call) == "0x0\n");
}

TEST_CASE("helper refuses to unload a busy gpu") {
    const auto paths = fixturePaths("sys_mod_loaded", "proc_busy");
    const auto call = FIXTURES / "proc_busy/acpi/call";
    const SavedFile file{call, "0x0\n"};

    const auto result = laptop_powerctl::helperGpuOff(paths);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Busy);
    REQUIRE(readText(call) == "0x0\n");
}

TEST_CASE("helper gpu off needs an acpi call node") {
    auto paths = fixturePaths("sys_acpi_loaded", "proc_empty");
    paths.modprobePath = FIXTURES / "no_such_modprobe";
    const auto result = laptop_powerctl::helperGpuOff(paths);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
    REQUIRE(std::filesystem::exists(FIXTURES / "sys_acpi_loaded/module/nvidia_drm"));
}

TEST_CASE("helper gpu off loads acpi_call before touching modules") {
    TempDir directory;
    const auto log = directory.path / "modprobe.log";
    const auto modprobe = directory.path / "modprobe";
    writeScript(modprobe, "#!/bin/sh\nprintf '%s\\n' \"$*\" > \"$MODPROBE_LOG\"\nexit 1\n");
    auto paths = fixturePaths("sys_acpi_loaded", "proc_empty");
    paths.modprobePath = modprobe;
    setenv("MODPROBE_LOG", log.string().c_str(), 1);

    const auto result = laptop_powerctl::helperGpuOff(paths);
    unsetenv("MODPROBE_LOG");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
    REQUIRE(readText(log) == "acpi_call\n");
    REQUIRE(std::filesystem::exists(FIXTURES / "sys_acpi_loaded/module/nvidia_drm"));
}

TEST_CASE("helper gpu off rejects a malformed firmware path") {
    const auto paths = fixturePaths("sys_acpi_loaded", "proc_acpi");
    const auto call = FIXTURES / "proc_acpi/acpi/call";
    const auto path = FIXTURES / "sys_acpi_loaded/bus/pci/devices/0000:01:00.0/firmware_node/path";
    const SavedFile node{path, "PEGP\n"};
    const SavedFile file{call, "0x0\n"};

    const auto result = laptop_powerctl::helperGpuOff(paths);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
    REQUIRE(readText(call) == "0x0\n");
    REQUIRE(std::filesystem::exists(FIXTURES / "sys_acpi_loaded/module/nvidia_drm"));
}

TEST_CASE("helper gpu off unbinds device functions before the acpi call") {
    const auto paths = fixturePaths("sys_acpi_off", "proc_acpi");
    const auto root = FIXTURES / "sys_acpi_off";
    const auto call = FIXTURES / "proc_acpi/acpi/call";
    const SavedFile file{call, "0x0\n"};
    const SavedFile nvidia{root / "bus/pci/drivers/nvidia/unbind", ""};
    const SavedFile audio{root / "bus/pci/drivers/snd_hda_intel/unbind", ""};

    const auto result = laptop_powerctl::helperGpuOff(paths);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Busy);
    REQUIRE(readText(root / "bus/pci/drivers/nvidia/unbind") == "0000:01:00.0");
    REQUIRE(readText(root / "bus/pci/drivers/snd_hda_intel/unbind") == "0000:01:00.1");
    REQUIRE(readText(call) == "0x0\n");
    REQUIRE(std::filesystem::exists(root / "module/snd_hda_intel"));
}

TEST_CASE("helper gpu off cuts power through the acpi off method") {
    const auto paths = fixturePaths("sys_acpi_free", "proc_acpi");
    const auto root = FIXTURES / "sys_acpi_free";
    const auto call = FIXTURES / "proc_acpi/acpi/call";
    const auto power = root / "bus/pci/devices/0000:01:00.0/power_state";
    const SavedFile file{call, "0x0\n"};
    const SavedFile state{power, "D0\n"};
    std::jthread responder{[&](std::stop_token token) {
        if (!waitForText(call, "._OFF", token))
            return;
        writeText(power, "D3cold\n");
    }};

    REQUIRE(laptop_powerctl::helperGpuOff(paths).has_value());
    responder.request_stop();
    REQUIRE(readText(call) == "0x0\n\\_SB_.PC00.PEG1.PEGP._OFF");
    REQUIRE(readText(power) == "D3cold\n");
    REQUIRE(std::filesystem::exists(root / "module/snd_hda_intel"));
}

TEST_CASE("helper gpu off reports a device that stays powered") {
    const auto paths = fixturePaths("sys_acpi_free", "proc_acpi");
    const auto call = FIXTURES / "proc_acpi/acpi/call";
    const SavedFile file{call, "0x0\n"};
    const SavedFile state{FIXTURES / "sys_acpi_free/bus/pci/devices/0000:01:00.0/power_state",
                          "D0\n"};

    const auto result = laptop_powerctl::helperGpuOff(paths);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
    REQUIRE(readText(call) == "0x0\n\\_SB_.PC00.PEG1.PEGP._OFF");
}

TEST_CASE("helper gpu on is a no-op when the gpu is powered") {
    const auto paths = fixturePaths("sys_acpi_free", "proc_acpi");
    const auto call = FIXTURES / "proc_acpi/acpi/call";
    const SavedFile file{call, "0x0\n"};

    REQUIRE(laptop_powerctl::helperGpuOn(paths).has_value());
    REQUIRE(readText(call) == "0x0\n");
}

TEST_CASE("helper gpu on restores the device through the acpi on method") {
    const auto paths = fixturePaths("sys_acpi_on", "proc_acpi");
    const auto root = FIXTURES / "sys_acpi_on";
    const auto call = FIXTURES / "proc_acpi/acpi/call";
    const auto power = root / "bus/pci/devices/0000:01:00.0/power_state";
    const auto probe = root / "bus/pci/drivers_probe";
    const auto driver = root / "bus/pci/devices/0000:01:00.0/driver";
    const SavedFile file{call, "0x0\n"};
    const SavedFile state{power, "D3cold\n"};
    const SavedFile rescan{root / "bus/pci/rescan", ""};
    const SavedFile probed{probe, ""};
    const RemovedPath link{driver};
    std::jthread responder{[&](std::stop_token token) {
        if (!waitForText(call, "._ON", token))
            return;
        writeText(power, "D0\n");
        if (!waitForText(probe, "0000:01:00.1", token))
            return;
        std::error_code error;
        std::filesystem::create_symlink(root / "bus/pci/drivers/nvidia", driver, error);
    }};

    REQUIRE(laptop_powerctl::helperGpuOn(paths).has_value());
    responder.request_stop();
    REQUIRE(readText(call) == "0x0\n\\_SB_.PC00.PEG1.PEGP._ON");
    REQUIRE(readText(root / "bus/pci/rescan") == "1");
    REQUIRE(readText(probe) == "0000:01:00.1");
    REQUIRE(std::filesystem::is_symlink(driver));
    REQUIRE(std::filesystem::exists(root / "module/nvidia_drm"));
}

TEST_CASE("helper sanitizes the environment before dispatch") {
    setenv("PYTHONPATH", "/tmp/laptop-powerctl-should-not-survive", 1);
    const pid_t pid = fork();
    REQUIRE(pid >= 0);
    if (pid == 0) {
        laptop_powerctl::sanitizeEnvironment();
        const char* pythonPath = std::getenv("PYTHONPATH");
        const char* path = std::getenv("PATH");
        _exit(pythonPath == nullptr && path != nullptr ? 0 : 1);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) == -1) {
        if (errno != EINTR) {
            unsetenv("PYTHONPATH");
            FAIL("waitpid failed");
        }
    }
    REQUIRE(WIFEXITED(status));
    REQUIRE(WEXITSTATUS(status) == 0);
    REQUIRE(std::getenv("PYTHONPATH") != nullptr);
    unsetenv("PYTHONPATH");
}

TEST_CASE("helper rejects a wrong argument count") {
    const std::vector<std::string> command{LAPTOP_POWERCTL_HELPER_BINARY};
    const auto status = laptop_powerctl::runCommandStatus(command);
    REQUIRE(status.has_value());
    if (*status == 1)
        SKIP("the test user is not in the wheel or sudo group");
    REQUIRE(*status == 2);
}

TEST_CASE("helper rejects extra arguments") {
    const std::vector<std::string> command{LAPTOP_POWERCTL_HELPER_BINARY, "gpu-on", "extra"};
    const auto status = laptop_powerctl::runCommandStatus(command);
    REQUIRE(status.has_value());
    if (*status == 1)
        SKIP("the test user is not in the wheel or sudo group");
    REQUIRE(*status == 2);
}
