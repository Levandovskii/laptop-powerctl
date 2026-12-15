#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/inotify.h>
#include <sys/stat.h>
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
    paths.devRoot = FIXTURES / "dev_empty";
    return paths;
}

std::string readText(const std::filesystem::path& path) {
    std::ifstream file{path, std::ios::binary};
    return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

std::string captureStderr(const std::function<void()>& action) {
    const auto path = std::filesystem::temp_directory_path() /
                      ("laptop-powerctl-helper-" + std::to_string(::getpid()) + ".err");
    std::fflush(stderr);
    const int saved = ::dup(STDERR_FILENO);
    const int descriptor = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (descriptor >= 0) {
        ::dup2(descriptor, STDERR_FILENO);
        ::close(descriptor);
    }
    action();
    std::fflush(stderr);
    if (saved >= 0) {
        ::dup2(saved, STDERR_FILENO);
        ::close(saved);
    }
    const std::string text = readText(path);
    std::error_code error;
    std::filesystem::remove(path, error);
    REQUIRE(descriptor >= 0);
    return text;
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

std::filesystem::path copyFixture(const std::filesystem::path& destination, std::string_view name) {
    const auto target = destination / name;
    std::filesystem::copy(FIXTURES / name,
                          target,
                          std::filesystem::copy_options::recursive |
                              std::filesystem::copy_options::copy_symlinks);
    return target;
}

laptop_powerctl::GpuPaths
copiedFixturePaths(const TempDir& directory, std::string_view sysfs, std::string_view proc) {
    auto paths = fixturePaths(sysfs, proc);
    paths.sysfsRoot = copyFixture(directory.path, sysfs);
    paths.procRoot = copyFixture(directory.path, proc);
    paths.devRoot = copyFixture(directory.path, "dev_empty");
    paths.pinPath = directory.path / "pin";
    paths.runDir = directory.path / "run";
    return paths;
}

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

bool waitForPath(const std::filesystem::path& path, const std::stop_token& token) {
    for (int attempt = 0; attempt < 600; ++attempt) {
        if (std::filesystem::exists(path))
            return true;
        if (token.stop_requested())
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    return false;
}

struct PowerTree {
    std::filesystem::path root;
    std::filesystem::path sys;
    std::filesystem::path proc;
    std::filesystem::path bridge;
    std::filesystem::path endpoint;

    PowerTree() {
        root = makeTempDir("laptop-powerctl-power-tree");
        sys = root / "sys";
        proc = root / "proc";
        bridge = sys / "devices/pci0000:00/0000:00:01.0";
        endpoint = bridge / "0000:01:00.0";
        std::filesystem::create_directories(endpoint / "firmware_node");
        std::filesystem::create_directories(endpoint / "power");
        writeText(endpoint / "vendor", "0x10de\n");
        writeText(endpoint / "class", "0x030000\n");
        writeText(endpoint / "boot_vga", "0\n");
        writeText(endpoint / "power_state", "D3cold\n");
        writeText(endpoint / "firmware_node/path", "\\_SB_.PC00.PEG1.PEGP\n");
        const auto function = bridge / "0000:01:00.1";
        std::filesystem::create_directories(function);
        writeText(function / "vendor", "0x10de\n");
        writeText(function / "class", "0x040300\n");
        writeText(function / "boot_vga", "0\n");
        const auto devices = sys / "bus/pci/devices";
        std::filesystem::create_directories(devices);
        std::filesystem::create_directory_symlink(endpoint, devices / "0000:01:00.0");
        std::filesystem::create_directory_symlink(function, devices / "0000:01:00.1");
        writeText(sys / "bus/pci/rescan", "");
        writeText(sys / "bus/pci/drivers_probe", "");
        std::filesystem::create_directories(sys / "class/drm");
        std::filesystem::create_directories(sys / "module");
        std::filesystem::create_directories(bridge / "power");
        writeText(bridge / "power/control", "auto\n");
        std::filesystem::create_directories(bridge / "firmware_node");
        writeText(bridge / "firmware_node/real_power_state", "D3cold\n");
        std::filesystem::create_directories(proc / "acpi");
        writeText(proc / "acpi/call", "0x0\n");
    }

    ~PowerTree() {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }

    laptop_powerctl::GpuPaths paths() const {
        laptop_powerctl::GpuPaths value;
        value.sysfsRoot = sys;
        value.procRoot = proc;
        value.pinPath = root / "pin";
        value.runDir = root / "run";
        value.modprobePath = root / "modprobe";
        return value;
    }
};

}

TEST_CASE("helper keeps an already powered-off gpu untouched") {
    const TempDir directory;
    const auto paths = copiedFixturePaths(directory, "sys_gpu_unloaded", "proc_acpi");
    const auto call = paths.procRoot / "acpi/call";
    writeText(call, "0x0\n");

    REQUIRE(laptop_powerctl::helperGpuOff(paths).has_value());
    REQUIRE(readText(call) == "0x0\n");
}

TEST_CASE("helper refuses to unload a busy gpu") {
    const TempDir directory;
    const auto paths = copiedFixturePaths(directory, "sys_mod_loaded", "proc_busy");
    const auto call = paths.procRoot / "acpi/call";
    writeText(call, "0x0\n");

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
    const TempDir directory;
    const auto paths = copiedFixturePaths(directory, "sys_acpi_loaded", "proc_acpi");
    const auto call = paths.procRoot / "acpi/call";
    const auto path = paths.sysfsRoot / "bus/pci/devices/0000:01:00.0/firmware_node/path";
    writeText(path, "PEGP\n");
    writeText(call, "0x0\n");

    const auto result = laptop_powerctl::helperGpuOff(paths);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
    REQUIRE(readText(call) == "0x0\n");
    REQUIRE(std::filesystem::exists(paths.sysfsRoot / "module/nvidia_drm"));
}

TEST_CASE("helper gpu off unbinds device functions before the acpi call") {
    const TempDir directory;
    const auto paths = copiedFixturePaths(directory, "sys_acpi_off", "proc_acpi");
    const auto root = paths.sysfsRoot;
    const auto call = paths.procRoot / "acpi/call";
    writeText(call, "0x0\n");
    writeText(root / "bus/pci/drivers/nvidia/unbind", "");
    writeText(root / "bus/pci/drivers/snd_hda_intel/unbind", "");

    const auto result = laptop_powerctl::helperGpuOff(paths);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Busy);
    REQUIRE(readText(root / "bus/pci/drivers/nvidia/unbind") == "0000:01:00.0");
    REQUIRE(readText(root / "bus/pci/drivers/snd_hda_intel/unbind") == "0000:01:00.1");
    REQUIRE(readText(call) == "0x0\n");
    REQUIRE(std::filesystem::exists(root / "module/snd_hda_intel"));
}

TEST_CASE("helper gpu off cuts power through the acpi off method") {
    const TempDir directory;
    const auto paths = copiedFixturePaths(directory, "sys_acpi_free", "proc_acpi");
    const auto root = paths.sysfsRoot;
    const auto call = paths.procRoot / "acpi/call";
    const auto power = root / "bus/pci/devices/0000:01:00.0/power_state";
    writeText(call, "0x0\n");
    writeText(power, "D0\n");
    std::atomic<bool> recordSaved{false};
    std::jthread responder{[&](std::stop_token token) {
        if (!waitForText(call, "._OFF", token))
            return;
        recordSaved = std::filesystem::exists(paths.runDir / "gpu-off");
        writeText(power, "D3cold\n");
    }};

    REQUIRE(laptop_powerctl::helperGpuOff(paths).has_value());
    responder.request_stop();
    REQUIRE(readText(call) == "0x0\n\\_SB_.PC00.PEG1.PEGP._OFF");
    REQUIRE(readText(power) == "D3cold\n");
    REQUIRE(recordSaved.load());
    REQUIRE(std::filesystem::exists(root / "module/snd_hda_intel"));
}

TEST_CASE("helper gpu off aborts before the acpi call when the record cannot be saved") {
    const TempDir directory;
    const auto paths = copiedFixturePaths(directory, "sys_acpi_free", "proc_acpi");
    const auto call = paths.procRoot / "acpi/call";
    writeText(call, "0x0\n");
    writeText(paths.sysfsRoot / "bus/pci/devices/0000:01:00.0/power_state", "D0\n");
    writeText(paths.runDir, "not a directory\n");

    const auto result = laptop_powerctl::helperGpuOff(paths);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Io);
    REQUIRE(readText(call) == "0x0\n");
}

TEST_CASE("helper gpu off clears the record when the acpi call fails") {
    const TempDir directory;
    const auto paths = copiedFixturePaths(directory, "sys_acpi_free", "proc_acpi");
    const auto call = paths.procRoot / "acpi/call";
    const auto record = paths.runDir / "gpu-off";
    writeText(call, "Error\n");
    writeText(paths.sysfsRoot / "bus/pci/devices/0000:01:00.0/power_state", "D0\n");

    const auto result = laptop_powerctl::helperGpuOff(paths);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
    REQUIRE(readText(call).contains("._OFF"));
    REQUIRE_FALSE(std::filesystem::exists(record));
}

TEST_CASE("helper gpu off records a device removed by the firmware") {
    const TempDir directory;
    const auto paths = copiedFixturePaths(directory, "sys_acpi_free", "proc_acpi");
    const auto root = paths.sysfsRoot;
    const auto call = paths.procRoot / "acpi/call";
    writeText(call, "0x0\n");
    writeText(root / "bus/pci/devices/0000:01:00.0/power_state", "D0\n");
    std::jthread responder{[&](std::stop_token token) {
        if (!waitForText(call, "._OFF", token))
            return;
        std::error_code error;
        std::filesystem::remove_all(root / "bus/pci/devices/0000:01:00.0", error);
        std::filesystem::remove_all(root / "bus/pci/devices/0000:01:00.1", error);
    }};

    REQUIRE(laptop_powerctl::helperGpuOff(paths).has_value());
    responder.request_stop();
    const auto record = paths.runDir / "gpu-off";
    REQUIRE(readText(record) == "acpi=\\_SB_.PC00.PEG1.PEGP\nvendor=nvidia\npci=0000:01:00.0\n"
                                "functions=0000:01:00.0,0000:01:00.1\n");
    struct stat info{};
    REQUIRE(::stat(record.c_str(), &info) == 0);
    REQUIRE((info.st_mode & 0777) == 0644);
    const auto detected = laptop_powerctl::gpuDetect(paths);
    REQUIRE(detected.has_value());
    REQUIRE(detected->vendor == laptop_powerctl::GpuVendor::Nvidia);
    REQUIRE(detected->power == laptop_powerctl::GpuPowerState::D3cold);
    REQUIRE(detected->acpiPath == "\\_SB_.PC00.PEG1.PEGP");
    REQUIRE(detected->pciPath.filename() == "0000:01:00.0");
    REQUIRE(detected->functions.size() == 2);
}

TEST_CASE("helper gpu off reports a device that stays powered") {
    const TempDir directory;
    const auto paths = copiedFixturePaths(directory, "sys_acpi_free", "proc_acpi");
    const auto call = paths.procRoot / "acpi/call";
    writeText(call, "0x0\n");
    writeText(paths.sysfsRoot / "bus/pci/devices/0000:01:00.0/power_state", "D0\n");

    const auto result = laptop_powerctl::helperGpuOff(paths);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
    REQUIRE(readText(call) == "0x0\n\\_SB_.PC00.PEG1.PEGP._OFF");
    REQUIRE_FALSE(std::filesystem::exists(paths.runDir / "gpu-off"));
}

TEST_CASE("helper refuses to unload a module that is stuck unloading") {
    TempDir directory;
    const auto proc = directory.path / "proc";
    std::filesystem::create_directories(proc / "acpi");
    writeText(proc / "acpi/call", "0x0\n");
    const std::string modules = "nvidia_drm 100 0 nvidia, Unloading 0x0000000000000000\n"
                                "nvidia_uvm 100 0 nvidia, Unloading 0x0000000000000000\n";
    writeText(proc / "modules", modules);
    auto paths = copiedFixturePaths(directory, "sys_mod_loaded", "proc_empty");
    paths.procRoot = proc;

    std::optional<laptop_powerctl::Error> failure;
    const std::string text = captureStderr([&] {
        const auto result = laptop_powerctl::helperGpuOff(paths);
        if (!result)
            failure = result.error();
    });

    REQUIRE(failure.has_value());
    REQUIRE(*failure == laptop_powerctl::Error::Busy);
    REQUIRE(text.find("nvidia_drm is stuck in the Unloading state; reboot required") !=
            std::string::npos);
    REQUIRE(readText(proc / "modules") == modules);
    REQUIRE(std::filesystem::exists(paths.sysfsRoot / "module/nvidia_drm"));
}

TEST_CASE("helper gpu on loads modules when the gpu is already powered") {
    PowerTree tree;
    writeScript(tree.root / "modprobe",
                std::string{"#!/bin/sh\nmkdir -p \""} + tree.sys.string() + "/module/$1\"\n");
    auto paths = tree.paths();
    writeText(tree.endpoint / "power_state", "D0\n");
    std::filesystem::create_directories(tree.sys / "module/nvidia");
    std::filesystem::create_directories(tree.sys / "module/nvidia_drm");
    std::filesystem::create_directories(tree.root / "drivers/nvidia");
    std::filesystem::create_directory_symlink(tree.root / "drivers/nvidia",
                                              tree.endpoint / "driver");
    const SavedFile call{tree.proc / "acpi/call", "0x0\n"};

    REQUIRE(laptop_powerctl::helperGpuOn(paths).has_value());
    REQUIRE(readText(tree.proc / "acpi/call") == "0x0\n");
}

TEST_CASE("helper gpu on restores the device through the acpi on method") {
    const TempDir directory;
    const auto paths = copiedFixturePaths(directory, "sys_acpi_on", "proc_acpi");
    const auto root = paths.sysfsRoot;
    const auto call = paths.procRoot / "acpi/call";
    const auto power = root / "bus/pci/devices/0000:01:00.0/power_state";
    const auto probe = root / "bus/pci/drivers_probe";
    const auto driver = root / "bus/pci/devices/0000:01:00.0/driver";
    writeText(call, "0x0\n");
    writeText(power, "D3cold\n");
    writeText(root / "bus/pci/rescan", "");
    writeText(probe, "");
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

TEST_CASE("helper gpu on restores the bridge before the firmware call") {
    PowerTree tree;
    writeScript(tree.root / "modprobe",
                std::string{"#!/bin/sh\nmkdir -p \""} + tree.sys.string() + "/module/$1\"\n");
    auto paths = tree.paths();
    paths.modprobePath = tree.root / "modprobe";
    const auto control = tree.bridge / "power/control";
    const auto realState = tree.bridge / "firmware_node/real_power_state";
    const auto power = tree.endpoint / "power_state";
    const auto call = tree.proc / "acpi/call";

    const int descriptor = inotify_init1(IN_NONBLOCK);
    REQUIRE(descriptor >= 0);
    const int bridgeWatch =
        inotify_add_watch(descriptor, (tree.bridge / "power").c_str(), IN_CLOSE_WRITE);
    const int acpiWatch =
        inotify_add_watch(descriptor, (tree.proc / "acpi").c_str(), IN_CLOSE_WRITE);
    const int pciWatch =
        inotify_add_watch(descriptor, (tree.sys / "bus/pci").c_str(), IN_CLOSE_WRITE);
    const int moduleWatch = inotify_add_watch(descriptor, (tree.sys / "module").c_str(), IN_CREATE);
    REQUIRE(bridgeWatch >= 0);
    REQUIRE(acpiWatch >= 0);
    REQUIRE(pciWatch >= 0);
    REQUIRE(moduleWatch >= 0);

    std::mutex mutex;
    std::vector<std::string> events;
    const auto record = [&](std::string name) {
        const std::lock_guard lock{mutex};
        events.push_back(std::move(name));
    };
    const auto consume = [&] {
        bool found = false;
        std::array<char, 4096> buffer{};
        while (true) {
            const ssize_t length = ::read(descriptor, buffer.data(), buffer.size());
            if (length <= 0)
                break;
            found = true;
            for (ssize_t offset = 0; offset < length;) {
                const auto* event = reinterpret_cast<const inotify_event*>(buffer.data() + offset);
                offset += static_cast<ssize_t>(sizeof(inotify_event) + event->len);
                const std::string name = event->len > 0 ? event->name : "";
                if (event->wd == bridgeWatch && name == "control")
                    record("control");
                else if (event->wd == acpiWatch && name == "call")
                    record("call");
                else if (event->wd == pciWatch && name == "rescan")
                    record("rescan");
                else if (event->wd == pciWatch && name == "drivers_probe")
                    record("probe");
                else if (event->wd == moduleWatch && (event->mask & IN_CREATE) != 0)
                    record("module");
            }
        }
        return found;
    };
    std::atomic<bool> stop{false};
    std::jthread watcher{[&] {
        while (!stop.load()) {
            if (!consume())
                std::this_thread::sleep_for(std::chrono::milliseconds{2});
        }
        consume();
    }};

    std::jthread responder{[&](std::stop_token token) {
        if (!waitForText(control, "on", token))
            return;
        writeText(realState, "D0\n");
        if (!waitForText(call, "._ON", token))
            return;
        if (!waitForText(tree.sys / "bus/pci/rescan", "1", token))
            return;
        if (!waitForText(tree.sys / "bus/pci/drivers_probe", "0000:01:00.1", token))
            return;
        if (!waitForPath(tree.sys / "module/nvidia_uvm", token))
            return;
        writeText(power, "D0\n");
        std::error_code error;
        std::filesystem::create_directory_symlink(
            tree.root / "drivers/nvidia", tree.endpoint / "driver", error);
    }};

    const auto result = laptop_powerctl::helperGpuOn(paths);
    responder.request_stop();
    stop = true;
    watcher.join();
    responder.join();
    ::close(descriptor);

    REQUIRE(result.has_value());
    REQUIRE(readText(control) == "auto");
    REQUIRE(readText(realState) == "D0\n");
    REQUIRE(readText(call).contains("._ON"));
    REQUIRE(readText(tree.sys / "bus/pci/rescan") == "1");
    REQUIRE(readText(tree.sys / "bus/pci/drivers_probe") == "0000:01:00.1");
    REQUIRE(std::filesystem::exists(tree.sys / "module/nvidia_drm"));
    REQUIRE(std::filesystem::exists(tree.sys / "module/nvidia_uvm"));

    std::vector<std::string> order;
    for (const auto& event : events) {
        if (order.empty() || order.back() != event)
            order.push_back(event);
    }
    REQUIRE(order.size() == 6);
    REQUIRE(order[0] == "control");
    REQUIRE(order[1] == "call");
    REQUIRE(order[2] == "control");
    REQUIRE(order[3] == "rescan");
    REQUIRE(order[4] == "probe");
    REQUIRE(order[5] == "module");
}

TEST_CASE("helper gpu on keeps the firmware call back when the bridge stays off") {
    PowerTree tree;
    auto paths = tree.paths();
    paths.modprobePath = tree.root / "missing-modprobe";
    const auto control = tree.bridge / "power/control";
    const auto call = tree.proc / "acpi/call";

    const auto result = laptop_powerctl::helperGpuOn(paths);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
    REQUIRE(readText(call) == "0x0\n");
    REQUIRE(readText(control) == "auto");
    REQUIRE(readText(tree.bridge / "firmware_node/real_power_state") == "D3cold\n");
}

TEST_CASE("helper gpu on recovers a device that was removed and clears the record") {
    PowerTree tree;
    auto paths = tree.paths();
    const auto devices = tree.sys / "bus/pci/devices";
    std::error_code error;
    std::filesystem::remove(devices / "0000:01:00.0", error);
    std::filesystem::remove(devices / "0000:01:00.1", error);
    std::filesystem::remove_all(tree.endpoint, error);
    std::filesystem::remove_all(tree.bridge / "0000:01:00.1", error);
    writeScript(tree.root / "modprobe",
                std::string{"#!/bin/sh\nmkdir -p \""} + tree.sys.string() + "/module/$1\"\n");
    paths.modprobePath = tree.root / "modprobe";
    const auto call = tree.proc / "acpi/call";
    writeText(call, "0x0\n");
    const auto record = paths.runDir / "gpu-off";
    std::filesystem::create_directories(paths.runDir);
    writeText(record,
              "acpi=\\_SB_.PC00.PEG1.PEGP\nvendor=nvidia\npci=0000:01:00.0\n"
              "functions=0000:01:00.0,0000:01:00.1\n");

    std::jthread responder{[&](std::stop_token token) {
        if (!waitForText(call, "._ON", token))
            return;
        const auto endpoint = devices / "0000:01:00.0";
        std::error_code createError;
        std::filesystem::create_directories(endpoint / "firmware_node", createError);
        writeText(endpoint / "vendor", "0x10de\n");
        writeText(endpoint / "class", "0x030000\n");
        writeText(endpoint / "boot_vga", "0\n");
        writeText(endpoint / "power_state", "D0\n");
        writeText(endpoint / "firmware_node/path", "\\_SB_.PC00.PEG1.PEGP\n");
        std::filesystem::create_directories(tree.root / "drivers/nvidia", createError);
        std::filesystem::create_directory_symlink(
            tree.root / "drivers/nvidia", endpoint / "driver", createError);
    }};

    REQUIRE(laptop_powerctl::gpuDetect(paths)->power == laptop_powerctl::GpuPowerState::D3cold);
    REQUIRE(laptop_powerctl::helperGpuOn(paths).has_value());
    responder.request_stop();
    REQUIRE(readText(call).contains("._ON"));
    REQUIRE(readText(tree.sys / "bus/pci/rescan") == "1");
    REQUIRE(readText(tree.sys / "bus/pci/drivers_probe") == "0000:01:00.1");
    REQUIRE(std::filesystem::exists(tree.sys / "module/nvidia_drm"));
    REQUIRE(std::filesystem::exists(tree.sys / "module/nvidia_uvm"));
    REQUIRE_FALSE(std::filesystem::exists(record));
    REQUIRE(laptop_powerctl::gpuDetect(paths).has_value());
}

TEST_CASE("helper gpu on recovers a removed device through its saved bridge") {
    PowerTree tree;
    auto paths = tree.paths();
    const auto devices = tree.sys / "bus/pci/devices";
    std::error_code error;
    std::filesystem::remove(devices / "0000:01:00.0", error);
    std::filesystem::remove(devices / "0000:01:00.1", error);
    std::filesystem::remove_all(tree.endpoint, error);
    std::filesystem::remove_all(tree.bridge / "0000:01:00.1", error);
    std::filesystem::create_directory_symlink(tree.bridge, devices / "0000:00:01.0", error);
    REQUIRE_FALSE(error);
    writeScript(tree.root / "modprobe",
                std::string{"#!/bin/sh\nmkdir -p \""} + tree.sys.string() + "/module/$1\"\n");
    paths.modprobePath = tree.root / "modprobe";
    const auto call = tree.proc / "acpi/call";
    writeText(call, "0x0\n");
    const auto control = tree.bridge / "power/control";
    const auto realState = tree.bridge / "firmware_node/real_power_state";
    const auto record = paths.runDir / "gpu-off";
    std::filesystem::create_directories(paths.runDir);
    writeText(record,
              "acpi=\\_SB_.PC00.PEG1.PEGP\nvendor=nvidia\npci=0000:01:00.0\n"
              "bridge=0000:00:01.0\nfunctions=0000:01:00.0,0000:01:00.1\n");

    const auto detected = laptop_powerctl::gpuDetect(paths);
    REQUIRE(detected.has_value());
    REQUIRE(detected->pciPath == tree.endpoint);

    std::jthread responder{[&](std::stop_token token) {
        if (!waitForText(control, "on", token))
            return;
        writeText(realState, "D0\n");
        if (!waitForText(call, "._ON", token))
            return;
        std::error_code createError;
        std::filesystem::create_directories(tree.endpoint, createError);
        writeText(tree.endpoint / "vendor", "0x10de\n");
        writeText(tree.endpoint / "class", "0x030000\n");
        writeText(tree.endpoint / "boot_vga", "0\n");
        writeText(tree.endpoint / "power_state", "D0\n");
        writeText(tree.endpoint / "firmware_node/path", "\\_SB_.PC00.PEG1.PEGP\n");
        std::filesystem::create_directories(tree.root / "drivers/nvidia", createError);
        std::filesystem::create_directory_symlink(
            tree.root / "drivers/nvidia", tree.endpoint / "driver", createError);
    }};

    REQUIRE(laptop_powerctl::helperGpuOn(paths).has_value());
    responder.request_stop();
    responder.join();
    REQUIRE(readText(call).contains("._ON"));
    REQUIRE(readText(control) == "auto");
    REQUIRE(readText(realState) == "D0\n");
    REQUIRE_FALSE(std::filesystem::exists(record));
}

TEST_CASE("helper gpu on keeps the record when the device cannot be resumed") {
    PowerTree tree;
    auto paths = tree.paths();
    std::error_code error;
    std::filesystem::remove(tree.sys / "bus/pci/devices/0000:01:00.0", error);
    std::filesystem::remove(tree.sys / "bus/pci/devices/0000:01:00.1", error);
    std::filesystem::remove_all(tree.endpoint, error);
    std::filesystem::remove(tree.proc / "acpi/call", error);
    paths.modprobePath = tree.root / "missing-modprobe";
    std::filesystem::create_directories(paths.runDir);
    const auto record = paths.runDir / "gpu-off";
    writeText(record,
              "acpi=\\_SB_.PC00.PEG1.PEGP\nvendor=nvidia\npci=0000:01:00.0\n"
              "functions=0000:01:00.0,0000:01:00.1\n");

    const auto result = laptop_powerctl::helperGpuOn(paths);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
    REQUIRE(std::filesystem::exists(record));
}

TEST_CASE("helper gpu load uses the configured modprobe path") {
    PowerTree tree;
    auto paths = tree.paths();
    const auto log = tree.root / "modprobe.log";
    writeScript(tree.root / "modprobe",
                std::string{"#!/bin/sh\nprintf '%s\\n' \"$*\" >> \"$MODPROBE_LOG\"\n"
                            "mkdir -p \""} +
                    tree.sys.string() + "/module/$1\"\n");
    paths.modprobePath = tree.root / "modprobe";
    setenv("MODPROBE_LOG", log.string().c_str(), 1);

    const auto result = laptop_powerctl::helperGpuLoad(paths);
    unsetenv("MODPROBE_LOG");
    REQUIRE(result.has_value());
    REQUIRE(readText(log) == "nvidia_drm\nnvidia_uvm\n");
}

TEST_CASE("helper gpu off wakes a runtime-suspended gpu before unloading") {
    PowerTree tree;
    std::filesystem::create_directories(tree.sys / "module/nvidia_drm");
    writeText(tree.endpoint / "power/control", "auto\n");
    const auto paths = tree.paths();

    std::optional<laptop_powerctl::Error> failure;
    const std::string text = captureStderr([&] {
        const auto result = laptop_powerctl::helperGpuOff(paths);
        if (!result)
            failure = result.error();
    });

    REQUIRE(failure.has_value());
    REQUIRE(*failure == laptop_powerctl::Error::Unsupported);
    REQUIRE(text.find("the dGPU is powered off and the driver did not resume; reboot required") !=
            std::string::npos);
    REQUIRE(readText(tree.endpoint / "power/control") == "auto");
    REQUIRE(readText(tree.endpoint / "power_state") == "D3cold\n");
    REQUIRE(std::filesystem::exists(tree.sys / "module/nvidia_drm"));
}

TEST_CASE("helper gpu off removes stale nvidia nodes") {
    TempDir directory;
    const auto dev = directory.path / "dev";
    std::filesystem::create_directories(dev / "nvidia-caps");
    std::filesystem::create_symlink("/dev/zero", dev / "nvidia0");
    std::filesystem::create_symlink("/dev/null", dev / "nvidiactl");
    std::filesystem::create_symlink("/dev/null", dev / "nvidia-caps/nvidia-cap1");
    auto paths = copiedFixturePaths(directory, "sys_gpu_unloaded", "proc_empty");
    paths.devRoot = dev;

    REQUIRE(laptop_powerctl::staleNvidiaNodes(paths) == 2);
    const auto result = laptop_powerctl::helperGpuOff(paths);
    REQUIRE(result.has_value());
    REQUIRE_FALSE(std::filesystem::exists(dev / "nvidia0"));
    REQUIRE_FALSE(std::filesystem::exists(dev / "nvidiactl"));
    REQUIRE_FALSE(std::filesystem::exists(dev / "nvidia-caps"));
}

TEST_CASE("stale nvidia nodes are kept while a module is loaded") {
    TempDir directory;
    const auto dev = directory.path / "dev";
    std::filesystem::create_directories(dev);
    std::filesystem::create_symlink("/dev/zero", dev / "nvidia0");
    auto paths = copiedFixturePaths(directory, "sys_mod_loaded", "proc_empty");
    paths.devRoot = dev;

    REQUIRE(laptop_powerctl::staleNvidiaNodes(paths) == 0);
    laptop_powerctl::cleanupStaleNvidiaNodes(paths);
    REQUIRE(std::filesystem::exists(dev / "nvidia0"));
}

TEST_CASE("stale node cleanup leaves non-character entries alone") {
    TempDir directory;
    const auto dev = directory.path / "dev";
    std::filesystem::create_directories(dev / "nvidia-directory");
    writeText(dev / "nvidia-file", "keep\n");
    auto paths = copiedFixturePaths(directory, "sys_gpu_unloaded", "proc_empty");
    paths.devRoot = dev;

    laptop_powerctl::cleanupStaleNvidiaNodes(paths);
    REQUIRE(std::filesystem::exists(dev / "nvidia-file"));
    REQUIRE(std::filesystem::exists(dev / "nvidia-directory"));
}

TEST_CASE("a stale node that cannot be removed is only a warning") {
    if (::geteuid() == 0)
        SKIP("root can remove a node in a read-only directory");
    TempDir directory;
    const auto dev = directory.path / "dev";
    std::filesystem::create_directories(dev);
    std::filesystem::create_symlink("/dev/zero", dev / "nvidia0");
    auto paths = copiedFixturePaths(directory, "sys_gpu_unloaded", "proc_empty");
    paths.devRoot = dev;
    std::filesystem::permissions(
        dev, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);

    const std::string text =
        captureStderr([&] { laptop_powerctl::cleanupStaleNvidiaNodes(paths); });
    std::filesystem::permissions(dev, std::filesystem::perms::owner_all);

    REQUIRE(std::filesystem::exists(dev / "nvidia0"));
    REQUIRE(text.find("warn:") != std::string::npos);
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

TEST_CASE("the helper lock serialises two operations") {
    TempDir directory;
    const auto runDir = directory.path / "run";
    const auto first = laptop_powerctl::helperLockAcquire(runDir, std::chrono::milliseconds{1000});
    REQUIRE(first.has_value());
    REQUIRE(std::filesystem::is_directory(runDir));
    const auto mode = std::filesystem::status(runDir).permissions() & std::filesystem::perms::all;
    REQUIRE(mode == (std::filesystem::perms::owner_all | std::filesystem::perms::group_read |
                     std::filesystem::perms::group_exec | std::filesystem::perms::others_read |
                     std::filesystem::perms::others_exec));
    const auto lockPath = runDir / "laptop-powerctl-helper.lock";
    struct stat info{};
    REQUIRE(::stat(lockPath.c_str(), &info) == 0);
    REQUIRE(S_ISREG(info.st_mode));
    REQUIRE((info.st_mode & 0777) == 0600);
    REQUIRE(info.st_uid == geteuid());

    const auto second = laptop_powerctl::helperLockAcquire(runDir, std::chrono::milliseconds{100});
    REQUIRE_FALSE(second.has_value());
    REQUIRE(second.error() == laptop_powerctl::Error::Busy);

    ::close(*first);
    const auto third = laptop_powerctl::helperLockAcquire(runDir, std::chrono::milliseconds{100});
    REQUIRE(third.has_value());
    ::close(*third);
}

TEST_CASE("a waiting helper lock is granted when the holder releases") {
    TempDir directory;
    const auto runDir = directory.path / "run";
    const auto first = laptop_powerctl::helperLockAcquire(runDir, std::chrono::milliseconds{1000});
    REQUIRE(first.has_value());
    std::jthread releaser{[descriptor = *first] {
        std::this_thread::sleep_for(std::chrono::milliseconds{100});
        ::close(descriptor);
    }};

    const auto second = laptop_powerctl::helperLockAcquire(runDir, std::chrono::milliseconds{2000});
    releaser.join();
    REQUIRE(second.has_value());
    ::close(*second);
}

TEST_CASE("helper lock tightens an old permissive lock file") {
    TempDir directory;
    const auto lockPath = directory.path / "laptop-powerctl-helper.lock";
    writeText(lockPath, "12345\n");
    REQUIRE(::chmod(lockPath.c_str(), 0644) == 0);

    const auto lock =
        laptop_powerctl::helperLockAcquire(directory.path, std::chrono::milliseconds{100});
    REQUIRE(lock.has_value());
    ::close(*lock);
    struct stat info{};
    REQUIRE(::stat(lockPath.c_str(), &info) == 0);
    REQUIRE(S_ISREG(info.st_mode));
    REQUIRE((info.st_mode & 0777) == 0600);
    REQUIRE(info.st_uid == geteuid());
    REQUIRE(readText(lockPath) == "12345\n");
}

TEST_CASE("a stale helper lock file does not block") {
    TempDir directory;
    const auto lockPath = directory.path / "laptop-powerctl-helper.lock";
    writeText(lockPath, "12345\n");

    const auto lock =
        laptop_powerctl::helperLockAcquire(directory.path, std::chrono::milliseconds{100});
    REQUIRE(lock.has_value());
    ::close(*lock);
    REQUIRE(readText(lockPath) == "12345\n");
}

TEST_CASE("two helper lock holders never interleave") {
    TempDir directory;
    const auto log = directory.path / "order.log";
    const auto append = [&log](std::string_view text) {
        std::ofstream file{log, std::ios::app | std::ios::binary};
        file.write(text.data(), static_cast<std::streamsize>(text.size()));
    };

    const pid_t pid = fork();
    REQUIRE(pid >= 0);
    if (pid == 0) {
        const auto lock =
            laptop_powerctl::helperLockAcquire(directory.path, std::chrono::milliseconds{5000});
        if (!lock)
            _exit(1);
        append("child\n");
        std::this_thread::sleep_for(std::chrono::milliseconds{150});
        append("child-end\n");
        _exit(0);
    }

    std::this_thread::sleep_for(std::chrono::milliseconds{50});
    const auto lock =
        laptop_powerctl::helperLockAcquire(directory.path, std::chrono::milliseconds{5000});
    REQUIRE(lock.has_value());
    append("parent\n");
    ::close(*lock);
    int status = 0;
    while (::waitpid(pid, &status, 0) == -1) {
        if (errno != EINTR)
            FAIL("waitpid failed");
    }
    REQUIRE(WIFEXITED(status));
    REQUIRE(WEXITSTATUS(status) == 0);
    REQUIRE(readText(log) == "child\nchild-end\nparent\n");
}

TEST_CASE("helper cpu power reports the package delta") {
    TempDir directory;
    const auto package = directory.path / "class/powercap/intel-rapl:0";
    const auto energy = package / "energy_uj";
    std::filesystem::create_directories(package);
    writeText(package / "name", "package-0\n");
    writeText(package / "max_energy_range_uj", "262143328850\n");
    writeText(energy, "1000000\n");
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = directory.path;

    std::jthread writer{[&] {
        std::this_thread::sleep_for(std::chrono::milliseconds{50});
        writeText(energy, "1500000\n");
    }};
    const auto result = laptop_powerctl::helperCpuPower(paths);
    writer.join();

    REQUIRE(result.has_value());
    REQUIRE(*result == Catch::Approx(5.0).epsilon(0.15));
}

TEST_CASE("helper cpu power accounts for a counter wrap") {
    TempDir directory;
    const auto package = directory.path / "class/powercap/intel-rapl:0";
    const auto energy = package / "energy_uj";
    std::filesystem::create_directories(package);
    writeText(package / "name", "package-0\n");
    writeText(package / "max_energy_range_uj", "10000000\n");
    writeText(energy, "9000000\n");
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = directory.path;

    std::jthread writer{[&] {
        std::this_thread::sleep_for(std::chrono::milliseconds{50});
        writeText(energy, "1000000\n");
    }};
    const auto result = laptop_powerctl::helperCpuPower(paths);
    writer.join();

    REQUIRE(result.has_value());
    REQUIRE(*result == Catch::Approx(20.0).epsilon(0.15));
}

TEST_CASE("helper cpu power sums every package") {
    TempDir directory;
    const std::array<std::string, 2> names{"intel-rapl:0", "intel-rapl:1"};
    std::vector<std::filesystem::path> energies;
    for (std::size_t index = 0; index < names.size(); ++index) {
        const auto package = directory.path / "class/powercap" / names[index];
        const auto energy = package / "energy_uj";
        std::filesystem::create_directories(package);
        writeText(package / "name", std::format("package-{}\n", index));
        writeText(package / "max_energy_range_uj", "262143328850\n");
        writeText(energy, "1000000\n");
        energies.push_back(energy);
    }
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = directory.path;

    std::jthread writer{[&] {
        std::this_thread::sleep_for(std::chrono::milliseconds{50});
        for (const auto& energy : energies)
            writeText(energy, "1500000\n");
    }};
    const auto result = laptop_powerctl::helperCpuPower(paths);
    writer.join();

    REQUIRE(result.has_value());
    REQUIRE(*result == Catch::Approx(10.0).epsilon(0.15));
}

TEST_CASE("helper cpu power fails without a powercap tree") {
    TempDir directory;
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = directory.path;

    const auto result = laptop_powerctl::helperCpuPower(paths);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
}

TEST_CASE("helper cpu power ignores the helper lock") {
    TempDir directory;
    const auto package = directory.path / "sys/class/powercap/intel-rapl:0";
    std::filesystem::create_directories(package);
    writeText(package / "name", "package-0\n");
    writeText(package / "max_energy_range_uj", "262143328850\n");
    writeText(package / "energy_uj", "1000000\n");
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = directory.path / "sys";
    paths.runDir = directory.path / "run";

    const pid_t pid = fork();
    REQUIRE(pid >= 0);
    if (pid == 0) {
        const auto lock =
            laptop_powerctl::helperLockAcquire(paths.runDir, std::chrono::milliseconds{1000});
        if (!lock)
            _exit(1);
        std::this_thread::sleep_for(std::chrono::milliseconds{500});
        _exit(0);
    }

    std::this_thread::sleep_for(std::chrono::milliseconds{100});
    const auto result = laptop_powerctl::helperCpuPower(paths);
    int status = 0;
    while (::waitpid(pid, &status, 0) == -1) {
        if (errno != EINTR)
            FAIL("waitpid failed");
    }
    REQUIRE(WIFEXITED(status));
    REQUIRE(WEXITSTATUS(status) == 0);
    REQUIRE(result.has_value());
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

TEST_CASE("helper rejects an invalid usb autosuspend value") {
    for (const auto* value : {"off", "1", "AUTO", "auto "}) {
        const std::vector<std::string> command{
            LAPTOP_POWERCTL_HELPER_BINARY, "usb-autosuspend", value};
        const auto status = laptop_powerctl::runCommandStatus(command);
        REQUIRE(status.has_value());
        if (*status == 1)
            SKIP("the test user is not in the wheel or sudo group");
        REQUIRE(*status == 2);
    }
}
