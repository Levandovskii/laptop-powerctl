#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <format>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include "laptop-powerctl/gpu.hpp"
#include "laptop-powerctl/pm.hpp"

namespace {

const std::filesystem::path FIXTURES{"tests/fixtures"};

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

std::filesystem::path defaultPin() {
    return std::filesystem::temp_directory_path() /
           ("laptop-powerctl-none-" + std::to_string(getpid()) + ".pin");
}

laptop_powerctl::GpuPaths fixturePaths(std::string_view sysfs,
                                       std::string_view proc,
                                       std::filesystem::path pin = defaultPin(),
                                       std::filesystem::path dev = {}) {
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = FIXTURES / sysfs;
    paths.procRoot = FIXTURES / proc;
    paths.pinPath = std::move(pin);
    paths.helperPath = "/bin/true";
    if (!dev.empty())
        paths.devRoot = std::move(dev);
    return paths;
}

struct TempDir {
    std::filesystem::path path;

    TempDir() : path(makeTempDir("laptop-powerctl-gpu-test")) {
    }

    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

struct CurrentPathGuard {
    std::filesystem::path previous;

    explicit CurrentPathGuard(const std::filesystem::path& path)
        : previous{std::filesystem::current_path()} {
        std::filesystem::current_path(path);
    }

    ~CurrentPathGuard() {
        std::error_code error;
        std::filesystem::current_path(previous, error);
    }

    CurrentPathGuard(const CurrentPathGuard&) = delete;
    CurrentPathGuard& operator=(const CurrentPathGuard&) = delete;
};

}

TEST_CASE("gpu state from module directory") {
    REQUIRE(laptop_powerctl::gpuStateOf(fixturePaths("sys_mod_loaded", "proc_empty")) ==
            laptop_powerctl::GpuState::Loaded);
    REQUIRE(laptop_powerctl::gpuStateOf(fixturePaths("sys_mod_core", "proc_empty")) ==
            laptop_powerctl::GpuState::Partial);
    REQUIRE(laptop_powerctl::gpuStateOf(fixturePaths("sys_mod_empty", "proc_empty")) ==
            laptop_powerctl::GpuState::Unloaded);
    REQUIRE(laptop_powerctl::gpuStateOf(fixturePaths("not_a_sysfs", "proc_empty")) ==
            laptop_powerctl::GpuState::Unknown);
}

TEST_CASE("module directory alone is not an nvidia gpu") {
    TempDir directory;
    const auto sysfs = directory.path / "sys_only_module";
    std::filesystem::create_directories(sysfs / "module");
    std::ofstream{sysfs / "module/.keep"} << "\n";
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = sysfs;
    paths.procRoot = FIXTURES / "proc_empty";
    paths.pinPath = directory.path / "gpu.pin";
    paths.helperPath = "/bin/true";
    const auto detected = laptop_powerctl::gpuDetect(paths);
    REQUIRE_FALSE(detected.has_value());
    REQUIRE(detected.error() == laptop_powerctl::Error::NotFound);
}

TEST_CASE("busy pids are found through file descriptors") {
    const auto busy = laptop_powerctl::gpuBusyPids(fixturePaths("sys_mod_loaded", "proc_busy"));
    REQUIRE(busy.has_value());
    REQUIRE(*busy == std::vector<pid_t>{1234});
    const auto idle = laptop_powerctl::gpuBusyPids(fixturePaths("sys_mod_loaded", "proc_empty"));
    REQUIRE(idle.has_value());
    REQUIRE(idle->empty());
}

TEST_CASE("a card10 descriptor does not mark card1 busy") {
    const auto busy = laptop_powerctl::gpuBusyPids(fixturePaths("sys_gpu_card1", "proc_card10"));
    REQUIRE(busy.has_value());
    REQUIRE(busy->empty());
}

TEST_CASE("nvidia device holders are busy") {
    const auto busy = laptop_powerctl::gpuBusyPids(
        fixturePaths("sys_gpu_card1", "proc_busy", defaultPin(), FIXTURES / "dev_nvidia"));
    REQUIRE(busy.has_value());
    auto sorted = *busy;
    std::ranges::sort(sorted);
    REQUIRE(sorted == std::vector<pid_t>{1234, 5678});
}

TEST_CASE("a process holding only the drm node is busy") {
    const auto busy = laptop_powerctl::gpuBusyPids(
        fixturePaths("sys_mod_loaded", "proc_busy", defaultPin(), FIXTURES / "no_such_dev"));
    REQUIRE(busy.has_value());
    REQUIRE(*busy == std::vector<pid_t>{1234});
}

TEST_CASE("module order respects dependencies") {
    REQUIRE(laptop_powerctl::unloadOrder() ==
            std::vector<std::string>{"nvidia_drm", "nvidia_uvm", "nvidia_modeset", "nvidia"});
    REQUIRE(laptop_powerctl::loadOrder() == std::vector<std::string>{"nvidia_drm", "nvidia_uvm"});
}

TEST_CASE("manual pin is a marker, not a pid") {
    TempDir directory;
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    REQUIRE(laptop_powerctl::gpuPinWrite(paths, true).has_value());
    std::ifstream file{paths.pinPath};
    std::string content;
    file >> content;
    REQUIRE(content == "manual");
    REQUIRE(laptop_powerctl::gpuPinned(paths));
    REQUIRE(laptop_powerctl::gpuPinWrite(paths, false).has_value());
}

TEST_CASE("pin lifecycle") {
    TempDir directory;
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    REQUIRE_FALSE(laptop_powerctl::gpuPinned(paths));
    REQUIRE(laptop_powerctl::gpuPinWrite(paths, true).has_value());
    REQUIRE(laptop_powerctl::gpuPinned(paths));
    REQUIRE(laptop_powerctl::gpuPinWrite(paths, false).has_value());
    REQUIRE_FALSE(laptop_powerctl::gpuPinned(paths));
}

TEST_CASE("stale pin is ignored") {
    TempDir directory;
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    {
        std::ofstream file{paths.pinPath};
        file << "999999\n";
    }
    REQUIRE_FALSE(laptop_powerctl::gpuPinned(paths));
    REQUIRE_FALSE(std::filesystem::exists(paths.pinPath));
}

TEST_CASE("a live pid pin blocks a manual pin") {
    TempDir directory;
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    {
        std::ofstream file{paths.pinPath};
        file << getpid() << "\n";
    }
    const auto result = laptop_powerctl::gpuPinWrite(paths, true);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Busy);
    REQUIRE(laptop_powerctl::gpuPinned(paths));
}

TEST_CASE("a held pin lock makes a second writer busy") {
    TempDir directory;
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    const int descriptor = ::open(paths.pinPath.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW, 0600);
    REQUIRE(descriptor >= 0);
    REQUIRE(flock(descriptor, LOCK_EX | LOCK_NB) == 0);
    const std::string content = "manual\n";
    REQUIRE(::write(descriptor, content.data(), content.size()) ==
            static_cast<ssize_t>(content.size()));

    const auto pinned = laptop_powerctl::gpuPinWrite(paths, true);
    REQUIRE_FALSE(pinned.has_value());
    REQUIRE(pinned.error() == laptop_powerctl::Error::Busy);
    const auto unpinned = laptop_powerctl::gpuPinWrite(paths, false);
    REQUIRE_FALSE(unpinned.has_value());
    REQUIRE(unpinned.error() == laptop_powerctl::Error::Busy);

    flock(descriptor, LOCK_UN);
    close(descriptor);
}

TEST_CASE("unpin is a no-op when the pin is missing") {
    TempDir directory;
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    REQUIRE(laptop_powerctl::gpuPinWrite(paths, false).has_value());
    REQUIRE_FALSE(std::filesystem::exists(paths.pinPath));
}

TEST_CASE("unpin reports a removal failure and keeps the pin") {
    if (::geteuid() == 0)
        SKIP("root ignores directory write permissions");
    TempDir directory;
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = FIXTURES / "sys_mod_loaded";
    paths.procRoot = FIXTURES / "proc_empty";
    paths.pinPath = "gpu.pin";
    paths.helperPath = "/bin/true";
    {
        CurrentPathGuard cwd{directory.path};
        REQUIRE(laptop_powerctl::gpuPinWrite(paths, true).has_value());
        REQUIRE(::chmod(directory.path.c_str(), 0555) == 0);
        const auto result = laptop_powerctl::gpuPinWrite(paths, false);
        REQUIRE(::chmod(directory.path.c_str(), 0700) == 0);
        REQUIRE_FALSE(result.has_value());
        REQUIRE(result.error() == laptop_powerctl::Error::Io);
    }
    REQUIRE(std::filesystem::exists(directory.path / "gpu.pin"));
    std::ifstream file{directory.path / "gpu.pin"};
    std::string content;
    file >> content;
    REQUIRE(content == "manual");
}

TEST_CASE("a symlink pin path is never followed") {
    TempDir directory;
    const auto target = directory.path / "target.pin";
    {
        std::ofstream file{target};
        file << "manual\n";
    }
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    std::filesystem::create_symlink(target, paths.pinPath);

    REQUIRE_FALSE(laptop_powerctl::gpuPinned(paths));
    REQUIRE_FALSE(laptop_powerctl::gpuPinWrite(paths, true).has_value());
    REQUIRE_FALSE(laptop_powerctl::gpuPinWrite(paths, false).has_value());

    std::ifstream file{target};
    std::string content;
    file >> content;
    REQUIRE(content == "manual");
    REQUIRE(std::filesystem::is_symlink(paths.pinPath));
}

TEST_CASE("module unload is refused when pinned") {
    TempDir directory;
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    REQUIRE(laptop_powerctl::gpuPinWrite(paths, true).has_value());
    const auto result = laptop_powerctl::gpuUnloadModules(paths, true);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Busy);
}

TEST_CASE("module unload is refused when busy") {
    auto paths = fixturePaths("sys_mod_loaded", "proc_busy");
    const auto result = laptop_powerctl::gpuUnloadModules(paths, true);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Busy);
}

TEST_CASE("module unload dry run prints the plan") {
    TempDir directory;
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    REQUIRE(laptop_powerctl::gpuUnloadModules(paths, true).has_value());
}

TEST_CASE("an unloaded module stack is a no-op") {
    TempDir directory;
    auto paths = fixturePaths("sys_gpu_unloaded", "proc_busy", directory.path / "gpu.pin");
    REQUIRE(laptop_powerctl::gpuUnloadModules(paths, true).has_value());
}

TEST_CASE("power off follows the configured method") {
    TempDir directory;
    auto config = laptop_powerctl::Config{};
    auto acpi = fixturePaths("sys_gpu_unloaded", "proc_acpi", directory.path / "gpu.pin");
    config.gpuOffMethod = "acpi";
    REQUIRE(laptop_powerctl::gpuUnload(acpi, config, true).has_value());

    auto automatic = fixturePaths("sys_gpu_unloaded", "proc_acpi", directory.path / "gpu.pin");
    const auto result = laptop_powerctl::gpuUnload(automatic, laptop_powerctl::Config{}, true);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
}

TEST_CASE("power on refuses an unsupported method") {
    TempDir directory;
    auto paths = fixturePaths("sys_gpu_unloaded", "proc_acpi", directory.path / "gpu.pin");
    const auto result = laptop_powerctl::gpuLoad(paths, laptop_powerctl::Config{}, true);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
}

TEST_CASE("gpu run falls back to modules without a power method") {
    TempDir directory;
    const auto systemDir = directory.path / "sys";
    std::filesystem::create_directories(systemDir / "module");
    std::filesystem::create_directories(systemDir / "class/drm");
    const auto device = systemDir / "bus/pci/devices/0000:01:00.0";
    std::filesystem::create_directories(device / "firmware_node");
    {
        std::ofstream{device / "vendor"} << "0x10de\n";
        std::ofstream{device / "class"} << "0x030000\n";
        std::ofstream{device / "boot_vga"} << "0\n";
        std::ofstream{device / "firmware_node/path"} << "\\_SB_.PC00.PEG1.PEGP\n";
    }
    const auto helper = directory.path / "helper";
    {
        std::ofstream file{helper};
        file << "#!/bin/sh\n"
                "case \"$1\" in\n"
                "  gpu-load) mkdir -p \"$SYSDIR/module/nvidia_drm\" ;;\n"
                "  gpu-unload) rm -rf \"$SYSDIR/module/nvidia_drm\" ;;\n"
                "esac\n";
    }
    std::filesystem::permissions(helper,
                                 std::filesystem::perms::owner_exec |
                                     std::filesystem::perms::owner_read |
                                     std::filesystem::perms::owner_write);
    setenv("SYSDIR", systemDir.c_str(), 1);
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = systemDir;
    paths.procRoot = FIXTURES / "proc_empty";
    paths.pinPath = directory.path / "gpu.pin";
    paths.helperPath = helper;
    const std::vector<std::string> command{"true"};
    const auto result = laptop_powerctl::gpuRun(paths, laptop_powerctl::Config{}, command);
    unsetenv("SYSDIR");
    REQUIRE(result.has_value());
    REQUIRE(*result == 0);
    REQUIRE(laptop_powerctl::gpuStateOf(paths) == laptop_powerctl::GpuState::Unloaded);
    REQUIRE_FALSE(laptop_powerctl::gpuPinned(paths));
}

TEST_CASE("gpu run powers on, runs and powers off") {
    TempDir directory;
    const auto systemDir = directory.path / "sys";
    std::filesystem::create_directories(systemDir / "module");
    std::filesystem::create_directories(systemDir / "class/drm");
    const auto device = systemDir / "bus/pci/devices/0000:01:00.0";
    std::filesystem::create_directories(device);
    {
        std::ofstream{device / "vendor"} << "0x1002\n";
        std::ofstream{device / "class"} << "0x030000\n";
        std::ofstream{device / "boot_vga"} << "0\n";
    }
    const auto helper = directory.path / "helper";
    const auto calls = directory.path / "calls.log";
    {
        std::ofstream file{helper};
        file << "#!/bin/sh\n"
                "printf '%s\\n' \"$*\" >> \"$CALLS\"\n";
    }
    std::filesystem::permissions(helper,
                                 std::filesystem::perms::owner_exec |
                                     std::filesystem::perms::owner_read |
                                     std::filesystem::perms::owner_write);
    setenv("CALLS", calls.c_str(), 1);
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = systemDir;
    paths.procRoot = FIXTURES / "proc_empty";
    paths.pinPath = directory.path / "gpu.pin";
    paths.helperPath = helper;
    const std::vector<std::string> command{"sh", "-c", "exit 7"};
    const auto result = laptop_powerctl::gpuRun(paths, laptop_powerctl::Config{}, command);
    unsetenv("CALLS");
    std::ifstream file{calls};
    std::string line;
    std::string everything;
    while (std::getline(file, line))
        everything += line + "\n";
    REQUIRE(result.has_value());
    REQUIRE(*result == 7);
    const auto on = everything.find("gpu-pm on");
    const auto off = everything.find("gpu-pm auto");
    REQUIRE(on != std::string::npos);
    REQUIRE(off != std::string::npos);
    REQUIRE(on < off);
    REQUIRE_FALSE(laptop_powerctl::gpuPinned(paths));
}

TEST_CASE("gpu run forwards sigterm to the child and cleans up") {
    TempDir directory;
    const auto systemDir = directory.path / "sys";
    std::filesystem::create_directories(systemDir / "module");
    std::filesystem::create_directories(systemDir / "class/drm");
    const auto device = systemDir / "bus/pci/devices/0000:01:00.0";
    std::filesystem::create_directories(device);
    {
        std::ofstream{device / "vendor"} << "0x1002\n";
        std::ofstream{device / "class"} << "0x030000\n";
        std::ofstream{device / "boot_vga"} << "0\n";
    }
    const auto helper = directory.path / "helper";
    {
        std::ofstream file{helper};
        file << "#!/bin/sh\nexit 0\n";
    }
    std::filesystem::permissions(helper,
                                 std::filesystem::perms::owner_exec |
                                     std::filesystem::perms::owner_read |
                                     std::filesystem::perms::owner_write);
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = systemDir;
    paths.procRoot = FIXTURES / "proc_empty";
    paths.pinPath = directory.path / "gpu.pin";
    paths.helperPath = helper;
    for (int iteration = 0; iteration < 20; ++iteration) {
        const auto childPidFile = directory.path / std::format("child.{}.pid", iteration);
        const std::vector<std::string> command{
            "sh", "-c", std::format("echo $$ > \"{}\"; exec sleep 60", childPidFile.string())};
        const pid_t runner = ::fork();
        REQUIRE(runner >= 0);
        if (runner == 0) {
            const auto result = laptop_powerctl::gpuRun(paths, laptop_powerctl::Config{}, command);
            if (!result)
                _exit(2);
            _exit(*result == 128 + SIGTERM ? 0 : 1);
        }
        pid_t childPid = 0;
        for (int attempt = 0; attempt < 400 && childPid <= 0; ++attempt) {
            std::ifstream file{childPidFile};
            if (file)
                file >> childPid;
            if (childPid <= 0)
                std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        REQUIRE(childPid > 0);
        REQUIRE(::kill(runner, SIGTERM) == 0);
        int status = 0;
        bool reaped = false;
        for (int attempt = 0; attempt < 600; ++attempt) {
            const pid_t done = ::waitpid(runner, &status, WNOHANG);
            if (done == runner) {
                reaped = true;
                break;
            }
            if (done == -1 && errno != EINTR)
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds{5});
        }
        if (!reaped) {
            ::kill(runner, SIGKILL);
            ::waitpid(runner, &status, 0);
        }
        if (::kill(childPid, 0) == 0)
            ::kill(childPid, SIGKILL);
        REQUIRE(reaped);
        REQUIRE(WIFEXITED(status));
        REQUIRE(WEXITSTATUS(status) == 0);
        REQUIRE(::kill(childPid, 0) == -1);
        REQUIRE(errno == ESRCH);
        REQUIRE_FALSE(std::filesystem::exists(paths.pinPath));
    }
}

TEST_CASE("gpu run reports sigint and still cleans up") {
    TempDir directory;
    const auto systemDir = directory.path / "sys";
    std::filesystem::create_directories(systemDir / "module");
    std::filesystem::create_directories(systemDir / "class/drm");
    const auto device = systemDir / "bus/pci/devices/0000:01:00.0";
    std::filesystem::create_directories(device);
    {
        std::ofstream{device / "vendor"} << "0x1002\n";
        std::ofstream{device / "class"} << "0x030000\n";
        std::ofstream{device / "boot_vga"} << "0\n";
    }
    const auto helper = directory.path / "helper";
    const auto calls = directory.path / "calls.log";
    {
        std::ofstream file{helper};
        file << "#!/bin/sh\n"
                "printf '%s\\n' \"$*\" >> \"$CALLS\"\n";
    }
    std::filesystem::permissions(helper,
                                 std::filesystem::perms::owner_exec |
                                     std::filesystem::perms::owner_read |
                                     std::filesystem::perms::owner_write);
    setenv("CALLS", calls.c_str(), 1);
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = systemDir;
    paths.procRoot = FIXTURES / "proc_empty";
    paths.pinPath = directory.path / "gpu.pin";
    paths.helperPath = helper;
    const std::vector<std::string> command{"sh", "-c", "kill -INT $$"};
    const auto result = laptop_powerctl::gpuRun(paths, laptop_powerctl::Config{}, command);
    unsetenv("CALLS");
    std::ifstream file{calls};
    std::string line;
    std::string everything;
    while (std::getline(file, line))
        everything += line + "\n";
    REQUIRE(result.has_value());
    REQUIRE(*result == 130);
    REQUIRE(everything.find("gpu-pm auto") != std::string::npos);
    REQUIRE_FALSE(laptop_powerctl::gpuPinned(paths));
}

namespace {

struct GpuTree {
    std::filesystem::path root;
    std::filesystem::path sysfs;
    std::filesystem::path proc;

    GpuTree() {
        root = makeTempDir("laptop-powerctl-gpu-tree");
        sysfs = root / "sys";
        proc = root / "proc";
        std::filesystem::create_directories(sysfs / "bus/pci/devices");
        std::filesystem::create_directories(sysfs / "class/drm");
        std::filesystem::create_directories(proc);
    }

    ~GpuTree() {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }

    void setAttribute(const std::filesystem::path& directory, const char* name, const char* value) {
        std::ofstream file{directory / name};
        file << value << "\n";
    }

    std::filesystem::path addGpu(const char* bdf, const char* vendor, const char* bootVga = "0") {
        const auto device = sysfs / "bus/pci/devices" / bdf;
        std::filesystem::create_directories(device);
        setAttribute(device, "vendor", vendor);
        setAttribute(device, "class", "0x030000");
        setAttribute(device, "boot_vga", bootVga);
        return device;
    }

    std::filesystem::path addFunction(const char* bdf) {
        const auto device = sysfs / "bus/pci/devices" / bdf;
        std::filesystem::create_directories(device);
        setAttribute(device, "vendor", "0x10de");
        setAttribute(device, "class", "0x040300");
        setAttribute(device, "boot_vga", "0");
        return device;
    }

    void addAcpi(const std::filesystem::path& device, const char* path = "\\_SB_.PC00.PEG1.PEGP") {
        std::filesystem::create_directories(device / "firmware_node");
        setAttribute(device / "firmware_node", "path", path);
    }

    void addRuntimeStatus(const std::filesystem::path& device, const char* status) {
        std::filesystem::create_directories(device / "power");
        setAttribute(device / "power", "runtime_status", status);
    }

    void setPowerState(const std::filesystem::path& device, const char* state) {
        setAttribute(device, "power_state", state);
    }

    void addCard(const char* name, const std::filesystem::path& device, const char* number = "") {
        const auto card = sysfs / "class/drm" / name;
        std::filesystem::create_directories(card);
        std::filesystem::create_symlink(device, card / "device");
        if (*number != '\0')
            setAttribute(card, "dev", number);
    }

    void addPid(pid_t pid, const std::filesystem::path& target) {
        const auto descriptors = proc / std::to_string(pid) / "fd";
        std::filesystem::create_directories(descriptors);
        std::filesystem::create_symlink(target, descriptors / "0");
    }

    laptop_powerctl::GpuPaths paths() const {
        laptop_powerctl::GpuPaths value;
        value.sysfsRoot = sysfs;
        value.procRoot = proc;
        value.devRoot = root / "dev";
        value.pinPath = root / "pin";
        value.runDir = root / "run";
        value.helperPath = "/bin/true";
        return value;
    }
};

}

TEST_CASE("runtime pm off succeeds when power_state is absent") {
    GpuTree tree;
    tree.addGpu("0000:01:00.0", "0x1002");
    const auto paths = tree.paths();
    auto config = laptop_powerctl::Config{};
    REQUIRE(laptop_powerctl::gpuUnload(paths, config, false).has_value());
}

TEST_CASE("runtime pm off rejects an unknown power_state attribute") {
    GpuTree tree;
    const auto device = tree.addGpu("0000:01:00.0", "0x1002");
    tree.setPowerState(device, "D4");
    const auto paths = tree.paths();
    auto config = laptop_powerctl::Config{};
    const auto result = laptop_powerctl::gpuUnload(paths, config, false);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
}

TEST_CASE("runtime pm off propagates a detection error after the helper runs") {
    GpuTree tree;
    tree.addGpu("0000:01:00.0", "0x1002");
    const auto helper = tree.root / "helper";
    {
        std::ofstream file{helper};
        file << "#!/bin/sh\n"
                "mkdir -p \""
             << (tree.sysfs / "bus/pci/devices/0000:02:00.0").string()
             << "\"\n"
                "printf '0x1002\\n' > \""
             << (tree.sysfs / "bus/pci/devices/0000:02:00.0/vendor").string()
             << "\"\n"
                "printf '0x030000\\n' > \""
             << (tree.sysfs / "bus/pci/devices/0000:02:00.0/class").string()
             << "\"\n"
                "printf '0\\n' > \""
             << (tree.sysfs / "bus/pci/devices/0000:02:00.0/boot_vga").string() << "\"\n";
    }
    std::filesystem::permissions(helper,
                                 std::filesystem::perms::owner_exec |
                                     std::filesystem::perms::owner_read |
                                     std::filesystem::perms::owner_write);
    auto paths = tree.paths();
    paths.helperPath = helper;
    auto config = laptop_powerctl::Config{};
    const auto result = laptop_powerctl::gpuUnload(paths, config, false);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Ambiguous);
}

TEST_CASE("nvidia device is detected through pci and drm links") {
    GpuTree tree;
    const auto device = tree.addGpu("0000:01:00.0", "0x10de");
    tree.addAcpi(device);
    tree.addRuntimeStatus(device, "active");
    tree.setPowerState(device, "D3cold");
    tree.addCard("card1", device, "1:3");
    tree.addCard("renderD129", device);
    std::filesystem::create_directories(tree.proc / "driver/nvidia/gpus/0000:01:00.0");
    std::ofstream{tree.proc / "driver/nvidia/gpus/0000:01:00.0/power"}
        << "Runtime D3 status:          Not supported\n";

    const auto detected = laptop_powerctl::gpuDetect(tree.paths());
    REQUIRE(detected.has_value());
    REQUIRE(detected->vendor == laptop_powerctl::GpuVendor::Nvidia);
    REQUIRE(detected->power == laptop_powerctl::GpuPowerState::D3cold);
    REQUIRE(detected->acpiPath == "\\_SB_.PC00.PEG1.PEGP");
    REQUIRE(detected->cardNode == "/dev/dri/card1");
    REQUIRE(detected->renderNode == "/dev/dri/renderD129");
    REQUIRE(detected->runtimeStatus == "active");
    REQUIRE_FALSE(detected->runtimeD3);
    REQUIRE(laptop_powerctl::gpuDrmNodes(*detected) ==
            std::vector<std::string>{"/dev/dri/card1", "/dev/dri/renderD129"});
}

TEST_CASE("runtime d3 switches nvidia to runtime pm") {
    GpuTree tree;
    const auto device = tree.addGpu("0000:01:00.0", "0x10de");
    tree.addAcpi(device);
    tree.addRuntimeStatus(device, "suspended");
    std::filesystem::create_directories(tree.proc / "driver/nvidia/gpus/0000:01:00.0");
    std::ofstream{tree.proc / "driver/nvidia/gpus/0000:01:00.0/power"}
        << "Runtime D3 status:          Enabled\n";

    const auto detected = laptop_powerctl::gpuDetect(tree.paths());
    REQUIRE(detected.has_value());
    REQUIRE(detected->runtimeD3);
    REQUIRE(detected->runtimeStatus == "suspended");
    REQUIRE(laptop_powerctl::gpuResolveMethod(tree.paths(), laptop_powerctl::Config{}) ==
            laptop_powerctl::GpuOffMethod::RuntimePm);
}

TEST_CASE("amd device uses runtime pm") {
    GpuTree tree;
    const auto device = tree.addGpu("0000:01:00.0", "0x1002");
    tree.addRuntimeStatus(device, "active");

    const auto detected = laptop_powerctl::gpuDetect(tree.paths());
    REQUIRE(detected.has_value());
    REQUIRE(detected->vendor == laptop_powerctl::GpuVendor::Amd);
    REQUIRE(laptop_powerctl::gpuResolveMethod(tree.paths(), laptop_powerctl::Config{}) ==
            laptop_powerctl::GpuOffMethod::RuntimePm);
}

TEST_CASE("acpi method is refused on amd") {
    GpuTree tree;
    const auto device = tree.addGpu("0000:01:00.0", "0x1002");
    tree.addAcpi(device);
    tree.setPowerState(device, "D0");
    auto config = laptop_powerctl::Config{};
    config.gpuOffMethod = "acpi";

    const auto resolved = laptop_powerctl::gpuResolveMethod(tree.paths(), config);
    REQUIRE_FALSE(resolved.has_value());
    REQUIRE(resolved.error() == laptop_powerctl::Error::Unsupported);

    const auto detected = laptop_powerctl::gpuDetect(tree.paths());
    REQUIRE(detected.has_value());
    const auto readiness = laptop_powerctl::gpuReadiness(tree.paths(), config, *detected, {});
    REQUIRE_FALSE(readiness.safeToOff);
    REQUIRE(readiness.reason == "acpi-unsupported");

    const auto off = laptop_powerctl::helperGpuOff(tree.paths());
    REQUIRE_FALSE(off.has_value());
    REQUIRE(off.error() == laptop_powerctl::Error::Unsupported);
    const auto on = laptop_powerctl::helperGpuOn(tree.paths());
    REQUIRE_FALSE(on.has_value());
    REQUIRE(on.error() == laptop_powerctl::Error::Unsupported);
}

TEST_CASE("a slot collects all of its functions") {
    GpuTree tree;
    const auto device = tree.addGpu("0000:01:00.0", "0x10de");
    tree.addAcpi(device);
    tree.addFunction("0000:01:00.1");
    tree.addFunction("0000:02:00.0");

    const auto detected = laptop_powerctl::gpuDetect(tree.paths());
    REQUIRE(detected.has_value());
    REQUIRE(detected->functions == std::vector<std::filesystem::path>{
                                       tree.sysfs / "bus/pci/devices/0000:01:00.0",
                                       tree.sysfs / "bus/pci/devices/0000:01:00.1",
                                   });
}

TEST_CASE("the boot vga device is never chosen") {
    GpuTree tree;
    tree.addGpu("0000:00:02.0", "0x8086", "1");
    const auto discrete = tree.addGpu("0000:01:00.0", "0x10de");
    tree.addAcpi(discrete);

    const auto detected = laptop_powerctl::gpuDetect(tree.paths());
    REQUIRE(detected.has_value());
    REQUIRE(detected->vendor == laptop_powerctl::GpuVendor::Nvidia);
    REQUIRE(detected->pciPath == discrete);
}

TEST_CASE("two discrete gpus are ambiguous") {
    GpuTree tree;
    tree.addGpu("0000:01:00.0", "0x10de");
    tree.addGpu("0000:02:00.0", "0x1002");

    const auto detected = laptop_powerctl::gpuDetect(tree.paths());
    REQUIRE_FALSE(detected.has_value());
    REQUIRE(detected.error() == laptop_powerctl::Error::Ambiguous);
}

TEST_CASE("no discrete gpu is reported as not found") {
    GpuTree tree;

    const auto detected = laptop_powerctl::gpuDetect(tree.paths());
    REQUIRE_FALSE(detected.has_value());
    REQUIRE(detected.error() == laptop_powerctl::Error::NotFound);
}

TEST_CASE("gpu detect honours the saved off record when the device is gone") {
    GpuTree tree;
    const auto paths = tree.paths();
    std::filesystem::create_directories(paths.runDir);
    const auto record = paths.runDir / "gpu-off";
    {
        std::ofstream file{record};
        file << "acpi=\\_SB_.PC00.PEG1.PEGP\n"
                "vendor=nvidia\n"
                "pci=0000:01:00.0\n"
                "functions=0000:01:00.0,0000:01:00.1\n";
    }

    const auto detected = laptop_powerctl::gpuDetect(paths);
    REQUIRE(detected.has_value());
    REQUIRE(detected->vendor == laptop_powerctl::GpuVendor::Nvidia);
    REQUIRE(detected->power == laptop_powerctl::GpuPowerState::D3cold);
    REQUIRE(detected->acpiPath == "\\_SB_.PC00.PEG1.PEGP");
    REQUIRE(detected->pciPath == tree.sysfs / "bus/pci/devices/0000:01:00.0");
    REQUIRE(detected->functions == std::vector<std::filesystem::path>{
                                       tree.sysfs / "bus/pci/devices/0000:01:00.0",
                                       tree.sysfs / "bus/pci/devices/0000:01:00.1",
                                   });

    for (const auto* tampered : {"acpi=\\_SB_.PC00.PEG1.PEGP\nvendor=nvidia\npci=../x\n"
                                 "functions=0000:01:00.0\n",
                                 "acpi=\\_SB_.PC00.PEG1.PEGP\nvendor=nvidia\n"
                                 "pci=0000:01:00.0\nfunctions=../../etc/passwd\n",
                                 "acpi=\\_SB_.PC00.PEG1.PEGP\nvendor=intel\n"
                                 "pci=0000:01:00.0\nfunctions=0000:01:00.0\n",
                                 "acpi=\\_SB_.PC00.PEG1.PEGP\nvendor=nvidia\n"
                                 "pci=0000:01:00.0\nfunctions=0000:02:00.0\n",
                                 "acpi=\\_SB_.PC00.PEG1.PEGP\nvendor=nvidia\n"
                                 "pci=0000:01:00.0\nfunctions=0000:01:00.0\nunknown=1\n",
                                 "acpi=\\_SB_.PC00.PEG1.PEGP\nvendor=nvidia\n"
                                 "pci=0000:01:00.0\nbridge=../x\nfunctions=0000:01:00.0\n",
                                 "acpi=\\_SB_.PC00.PEG1.PEGP\nvendor=nvidia\n"
                                 "pci=0000:01:00.0\nbridge=0000:01:00.0\n"
                                 "functions=0000:01:00.0\n"}) {
        {
            std::ofstream file{record, std::ios::trunc};
            file << tampered;
        }
        const auto rejected = laptop_powerctl::gpuDetect(paths);
        REQUIRE_FALSE(rejected.has_value());
        REQUIRE(rejected.error() == laptop_powerctl::Error::NotFound);
    }
}

TEST_CASE("the saved off record is written and cleared") {
    GpuTree tree;
    const auto device = tree.addGpu("0000:01:00.0", "0x10de");
    tree.addAcpi(device);
    tree.addFunction("0000:01:00.1");
    const auto paths = tree.paths();
    const auto detected = laptop_powerctl::gpuDetect(paths);
    REQUIRE(detected.has_value());

    REQUIRE(laptop_powerctl::gpuOffRecordSave(paths, *detected).has_value());
    const auto record = paths.runDir / "gpu-off";
    REQUIRE(std::filesystem::exists(record));
    const auto loaded = laptop_powerctl::gpuOffRecordLoad(paths);
    REQUIRE(loaded.has_value());
    REQUIRE(loaded->acpiPath == "\\_SB_.PC00.PEG1.PEGP");
    REQUIRE(loaded->vendor == laptop_powerctl::GpuVendor::Nvidia);
    REQUIRE(loaded->pciName == "0000:01:00.0");
    REQUIRE(loaded->functionNames == std::vector<std::string>{"0000:01:00.0", "0000:01:00.1"});

    REQUIRE(laptop_powerctl::gpuOffRecordClear(paths).has_value());
    REQUIRE_FALSE(std::filesystem::exists(record));
    REQUIRE(laptop_powerctl::gpuOffRecordClear(paths).has_value());
}

TEST_CASE("the saved off record keeps the parent bridge") {
    GpuTree tree;
    const auto paths = tree.paths();
    laptop_powerctl::GpuDevice device;
    device.vendor = laptop_powerctl::GpuVendor::Nvidia;
    device.acpiPath = "\\_SB_.PC00.PEG1.PEGP";
    device.pciPath = tree.sysfs / "bus/pci/devices/0000:00:01.0/0000:01:00.0";
    device.functions = {device.pciPath, tree.sysfs / "bus/pci/devices/0000:01:00.1"};

    REQUIRE(laptop_powerctl::gpuOffRecordSave(paths, device).has_value());
    const auto loaded = laptop_powerctl::gpuOffRecordLoad(paths);
    REQUIRE(loaded.has_value());
    REQUIRE(loaded->bridgeName == "0000:00:01.0");
    REQUIRE(loaded->pciName == "0000:01:00.0");
    REQUIRE(loaded->functionNames == std::vector<std::string>{"0000:01:00.0", "0000:01:00.1"});
}

TEST_CASE("gpu detect places a synthetic device under its saved bridge") {
    GpuTree tree;
    const auto paths = tree.paths();
    std::filesystem::create_directories(paths.runDir);
    const auto record = paths.runDir / "gpu-off";
    {
        std::ofstream file{record};
        file << "acpi=\\_SB_.PC00.PEG1.PEGP\n"
                "vendor=nvidia\n"
                "pci=0000:01:00.0\n"
                "bridge=0000:00:01.0\n"
                "functions=0000:01:00.0\n";
    }

    const auto detected = laptop_powerctl::gpuDetect(paths);
    REQUIRE(detected.has_value());
    REQUIRE(detected->pciPath == tree.sysfs / "bus/pci/devices/0000:00:01.0/0000:01:00.0");
}

TEST_CASE("power state is mapped from sysfs") {
    GpuTree tree;
    const auto device = tree.addGpu("0000:01:00.0", "0x10de");
    tree.addAcpi(device);
    const auto powerOf = [&tree, &device](const char* state) {
        tree.setPowerState(device, state);
        const auto detected = laptop_powerctl::gpuDetect(tree.paths());
        REQUIRE(detected.has_value());
        return detected->power;
    };

    REQUIRE(powerOf("D0") == laptop_powerctl::GpuPowerState::D0);
    REQUIRE(powerOf("D1") == laptop_powerctl::GpuPowerState::D1);
    REQUIRE(powerOf("D2") == laptop_powerctl::GpuPowerState::D2);
    REQUIRE(powerOf("D3hot") == laptop_powerctl::GpuPowerState::D3hot);
    REQUIRE(powerOf("D3cold") == laptop_powerctl::GpuPowerState::D3cold);
    REQUIRE(powerOf("D4") == laptop_powerctl::GpuPowerState::Unknown);
}

TEST_CASE("missing firmware node leaves the method unset") {
    GpuTree tree;
    tree.addGpu("0000:01:00.0", "0x10de");

    const auto detected = laptop_powerctl::gpuDetect(tree.paths());
    REQUIRE(detected.has_value());
    REQUIRE(detected->acpiPath.empty());
    REQUIRE(detected->power == laptop_powerctl::GpuPowerState::Unknown);
    REQUIRE(laptop_powerctl::gpuResolveMethod(tree.paths(), laptop_powerctl::Config{}) ==
            laptop_powerctl::GpuOffMethod::None);
    auto config = laptop_powerctl::Config{};
    config.gpuOffMethod = "acpi";
    const auto forced = laptop_powerctl::gpuResolveMethod(tree.paths(), config);
    REQUIRE_FALSE(forced.has_value());
    REQUIRE(forced.error() == laptop_powerctl::Error::Unsupported);
}

TEST_CASE("gpu method resolution follows the configuration") {
    GpuTree tree;
    const auto device = tree.addGpu("0000:01:00.0", "0x10de");
    tree.addAcpi(device);
    std::filesystem::create_directories(tree.proc / "acpi");
    std::ofstream{tree.proc / "acpi/call"} << "0x0\n";
    auto config = laptop_powerctl::Config{};

    REQUIRE(laptop_powerctl::gpuResolveMethod(tree.paths(), config) ==
            laptop_powerctl::GpuOffMethod::None);

    config.gpuOffMethod = "runtime-pm";
    const auto forcedPm = laptop_powerctl::gpuResolveMethod(tree.paths(), config);
    REQUIRE_FALSE(forcedPm.has_value());
    REQUIRE(forcedPm.error() == laptop_powerctl::Error::Unsupported);

    config.gpuOffMethod = "acpi";
    REQUIRE(laptop_powerctl::gpuResolveMethod(tree.paths(), config) ==
            laptop_powerctl::GpuOffMethod::Acpi);

    config.gpuOffMethod = "none";
    REQUIRE(laptop_powerctl::gpuResolveMethod(tree.paths(), config) ==
            laptop_powerctl::GpuOffMethod::None);

    std::filesystem::remove(tree.proc / "acpi/call");
    config.gpuOffMethod = "acpi";
    REQUIRE(laptop_powerctl::gpuResolveMethod(tree.paths(), config) ==
            laptop_powerctl::GpuOffMethod::Acpi);
}

TEST_CASE("runtime d3 is the only automatic method") {
    GpuTree tree;
    const auto device = tree.addGpu("0000:01:00.0", "0x10de");
    tree.addAcpi(device);
    std::filesystem::create_directories(tree.proc / "driver/nvidia/gpus/0000:01:00.0");
    std::ofstream{tree.proc / "driver/nvidia/gpus/0000:01:00.0/power"}
        << "Runtime D3 status:          Enabled\n";
    auto config = laptop_powerctl::Config{};

    REQUIRE(laptop_powerctl::gpuResolveMethod(tree.paths(), config) ==
            laptop_powerctl::GpuOffMethod::RuntimePm);
    config.gpuOffMethod = "runtime-pm";
    REQUIRE(laptop_powerctl::gpuResolveMethod(tree.paths(), config) ==
            laptop_powerctl::GpuOffMethod::RuntimePm);
}

TEST_CASE("readiness reports busy and bound devices") {
    GpuTree tree;
    const auto device = tree.addGpu("0000:01:00.0", "0x1002");
    tree.addAcpi(device);
    const auto paths = tree.paths();
    const auto config = laptop_powerctl::Config{};

    auto readiness =
        laptop_powerctl::gpuReadiness(paths, config, *laptop_powerctl::gpuDetect(paths), {});
    REQUIRE(readiness.method == laptop_powerctl::GpuOffMethod::RuntimePm);
    REQUIRE(readiness.safeToOff);
    REQUIRE(readiness.reason.empty());

    const std::vector<pid_t> busy{42};
    readiness =
        laptop_powerctl::gpuReadiness(paths, config, *laptop_powerctl::gpuDetect(paths), busy);
    REQUIRE_FALSE(readiness.safeToOff);
    REQUIRE(readiness.reason == "busy");

    std::filesystem::create_directories(tree.root / "drivers/nvidia");
    std::filesystem::create_directory_symlink(tree.root / "drivers/nvidia", device / "driver");
    readiness =
        laptop_powerctl::gpuReadiness(paths, config, *laptop_powerctl::gpuDetect(paths), {});
    REQUIRE(readiness.safeToOff);
    REQUIRE(readiness.reason.empty());

    {
        std::ofstream{device / "vendor"} << "0x10de\n";
    }
    auto acpiConfig = config;
    acpiConfig.gpuOffMethod = "acpi";
    readiness =
        laptop_powerctl::gpuReadiness(paths, acpiConfig, *laptop_powerctl::gpuDetect(paths), {});
    REQUIRE(readiness.method == laptop_powerctl::GpuOffMethod::Acpi);
    REQUIRE_FALSE(readiness.safeToOff);
    REQUIRE(readiness.reason == "driver-bound");

    readiness =
        laptop_powerctl::gpuReadiness(paths, acpiConfig, *laptop_powerctl::gpuDetect(paths), busy);
    REQUIRE_FALSE(readiness.safeToOff);
    REQUIRE(readiness.reason == "busy");
}

TEST_CASE("readiness reports a missing power method") {
    GpuTree tree;
    const auto device = tree.addGpu("0000:01:00.0", "0x10de");
    tree.addAcpi(device);
    const auto paths = tree.paths();
    auto config = laptop_powerctl::Config{};

    auto readiness =
        laptop_powerctl::gpuReadiness(paths, config, *laptop_powerctl::gpuDetect(paths), {});
    REQUIRE(readiness.method == laptop_powerctl::GpuOffMethod::None);
    REQUIRE_FALSE(readiness.safeToOff);
    REQUIRE(readiness.reason == "method-none");

    config.gpuOffMethod = "runtime-pm";
    readiness =
        laptop_powerctl::gpuReadiness(paths, config, *laptop_powerctl::gpuDetect(paths), {});
    REQUIRE(readiness.reason == "no-pr3");
}

TEST_CASE("acpi readiness does not need a loaded acpi_call module") {
    GpuTree tree;
    const auto device = tree.addGpu("0000:01:00.0", "0x10de");
    tree.addAcpi(device);
    const auto paths = tree.paths();
    auto config = laptop_powerctl::Config{};
    config.gpuOffMethod = "acpi";
    REQUIRE_FALSE(std::filesystem::exists(tree.proc / "acpi/call"));

    const auto readiness =
        laptop_powerctl::gpuReadiness(paths, config, *laptop_powerctl::gpuDetect(paths), {});
    REQUIRE(readiness.method == laptop_powerctl::GpuOffMethod::Acpi);
    REQUIRE(readiness.safeToOff);
    REQUIRE(readiness.reason.empty());
}

TEST_CASE("busy pids follow the device number") {
    GpuTree tree;
    const auto device = tree.addGpu("0000:01:00.0", "0x10de");
    tree.addAcpi(device);
    tree.addCard("card1", device, "1:3");
    const auto byPath = tree.root / "dev/by-path";
    std::filesystem::create_directories(byPath);
    std::filesystem::create_symlink("/dev/null", byPath / "pci-0000:01:00.0-card");
    tree.addPid(4242, "/dev/dri/card10");
    tree.addPid(4343, byPath / "pci-0000:01:00.0-card");

    const auto busy = laptop_powerctl::gpuBusyPids(tree.paths());
    REQUIRE(busy.has_value());
    REQUIRE(*busy == std::vector<pid_t>{4343});
}

TEST_CASE("an unreadable proc root is an io error") {
    GpuTree tree;
    const auto device = tree.addGpu("0000:01:00.0", "0x10de");
    tree.addAcpi(device);
    tree.addCard("card1", device, "1:3");
    auto paths = tree.paths();
    paths.procRoot = FIXTURES / "not_a_proc";

    const auto busy = laptop_powerctl::gpuBusyPids(paths);
    REQUIRE_FALSE(busy.has_value());
    REQUIRE(busy.error() == laptop_powerctl::Error::Io);
}

namespace {

void writeFakeNvidiaSmi(const std::filesystem::path& binary,
                        const std::filesystem::path& marker,
                        const std::string& output) {
    std::ofstream file{binary};
    file << "#!/bin/sh\n"
         << "printf 'called\\n' >> \"" << marker.string() << "\"\n"
         << "printf '" << output << "\\n'\n";
    file.close();
    std::filesystem::permissions(binary,
                                 std::filesystem::perms::owner_exec |
                                     std::filesystem::perms::owner_read |
                                     std::filesystem::perms::owner_write);
}

}

TEST_CASE("gpu draw is off and never spawns without the module") {
    TempDir directory;
    const auto marker = directory.path / "called";
    const auto fake = directory.path / "nvidia-smi";
    writeFakeNvidiaSmi(fake, marker, "10.0");
    auto paths = fixturePaths("sys_gpu_unloaded", "proc_empty", directory.path / "gpu.pin");
    paths.nvidiaSmiPath = fake;

    const auto draw = laptop_powerctl::gpuDrawOf(paths);
    REQUIRE_FALSE(draw.moduleLoaded);
    REQUIRE_FALSE(draw.watts.has_value());
    REQUIRE(laptop_powerctl::gpuPowerText(draw, laptop_powerctl::GpuPowerState::D3cold) == "off");
    REQUIRE_FALSE(std::filesystem::exists(marker));
}

TEST_CASE("gpu draw is measured with a loaded module") {
    TempDir directory;
    const auto marker = directory.path / "called";
    const auto fake = directory.path / "nvidia-smi";
    writeFakeNvidiaSmi(fake, marker, "10.0");
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    paths.nvidiaSmiPath = fake;

    const auto draw = laptop_powerctl::gpuDrawOf(paths);
    REQUIRE(draw.moduleLoaded);
    REQUIRE(draw.watts.has_value());
    REQUIRE(*draw.watts == 10.0);
    REQUIRE(laptop_powerctl::gpuPowerText(draw, laptop_powerctl::GpuPowerState::D0) == "10.0 W");
    REQUIRE(std::filesystem::exists(marker));
}

TEST_CASE("gpu draw is unknown for garbage output") {
    TempDir directory;
    const auto marker = directory.path / "called";
    const auto fake = directory.path / "nvidia-smi";
    writeFakeNvidiaSmi(fake, marker, "N/A");
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    paths.nvidiaSmiPath = fake;

    const auto draw = laptop_powerctl::gpuDrawOf(paths);
    REQUIRE(draw.moduleLoaded);
    REQUIRE_FALSE(draw.watts.has_value());
    REQUIRE(laptop_powerctl::gpuPowerText(draw, laptop_powerctl::GpuPowerState::D0) == "unknown");
}

TEST_CASE("gpu draw is unknown when nvidia-smi is missing") {
    TempDir directory;
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    paths.nvidiaSmiPath = directory.path / "missing-nvidia-smi";

    const auto draw = laptop_powerctl::gpuDrawOf(paths);
    REQUIRE(draw.moduleLoaded);
    REQUIRE_FALSE(draw.watts.has_value());
    REQUIRE(laptop_powerctl::gpuPowerText(draw, laptop_powerctl::GpuPowerState::D0) == "unknown");
}

TEST_CASE("amd draw is read from the hwmon node") {
    GpuTree tree;
    const auto device = tree.addGpu("0000:01:00.0", "0x1002");
    std::filesystem::create_directories(tree.root / "drivers/amdgpu");
    std::filesystem::create_directory_symlink(tree.root / "drivers/amdgpu", device / "driver");
    std::filesystem::create_directories(device / "hwmon/hwmon0");
    tree.setAttribute(device / "hwmon/hwmon0", "power1_average", "15000000");

    const auto draw = laptop_powerctl::gpuDrawOf(tree.paths());
    REQUIRE(draw.moduleLoaded);
    REQUIRE(draw.watts.has_value());
    REQUIRE(*draw.watts == 15.0);
    REQUIRE(laptop_powerctl::gpuPowerText(draw, laptop_powerctl::GpuPowerState::D0) == "15.0 W");
}

TEST_CASE("a live module is not stuck") {
    TempDir directory;
    const auto proc = directory.path / "proc";
    std::filesystem::create_directories(proc);
    {
        std::ofstream file{proc / "modules"};
        file << "nvidia_drm 100 0 nvidia, Live 0x0000000000000000\n";
        file << "nvidia 100 2 nvidia_modeset, Live 0x0000000000000000\n";
    }
    laptop_powerctl::GpuPaths paths;
    paths.procRoot = proc;

    const auto status = laptop_powerctl::moduleStatus(proc, "nvidia_drm");
    REQUIRE(status.has_value());
    REQUIRE(status->state == "Live");
    REQUIRE(status->refCount == 0);
    REQUIRE_FALSE(laptop_powerctl::moduleStuck(*status));
    REQUIRE_FALSE(laptop_powerctl::gpuStuckModule(paths).has_value());
}

TEST_CASE("an unloading module is stuck") {
    TempDir directory;
    const auto proc = directory.path / "proc";
    std::filesystem::create_directories(proc);
    {
        std::ofstream file{proc / "modules"};
        file << "nvidia 100 -1 - Unloading 0x0000000000000000\n";
    }
    laptop_powerctl::GpuPaths paths;
    paths.procRoot = proc;

    const auto status = laptop_powerctl::moduleStatus(proc, "nvidia");
    REQUIRE(status.has_value());
    REQUIRE(status->state == "Unloading");
    REQUIRE(status->refCount == -1);
    REQUIRE(laptop_powerctl::moduleStuck(*status));
    const auto stuck = laptop_powerctl::gpuStuckModule(paths);
    REQUIRE(stuck.has_value());
    REQUIRE(stuck->name == "nvidia");
    REQUIRE(stuck->state == "Unloading");
}

TEST_CASE("a negative refcount alone marks a module stuck") {
    TempDir directory;
    const auto proc = directory.path / "proc";
    std::filesystem::create_directories(proc);
    {
        std::ofstream file{proc / "modules"};
        file << "nvidia 100 -1 - Live 0x0000000000000000\n";
    }

    const auto status = laptop_powerctl::moduleStatus(proc, "nvidia");
    REQUIRE(status.has_value());
    REQUIRE(status->state == "Unloading");
    REQUIRE(laptop_powerctl::moduleStuck(*status));
}

TEST_CASE("an unreadable modules file leaves the module unchecked") {
    REQUIRE_FALSE(laptop_powerctl::moduleStatus(FIXTURES / "not_a_proc", "nvidia").has_value());
}
