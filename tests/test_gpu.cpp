#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "niri-powerctl/gpu.hpp"
#include "niri-powerctl/session.hpp"

namespace {

const std::filesystem::path FIXTURES{"tests/fixtures"};

niri_powerctl::GpuPaths fixturePaths(std::string_view sysfs,
                                     std::string_view proc,
                                     std::filesystem::path pin = "/tmp/niri-powerctl-none.pin") {
    niri_powerctl::GpuPaths paths;
    paths.sysfsRoot = FIXTURES / sysfs;
    paths.procRoot = FIXTURES / proc;
    paths.pinPath = std::move(pin);
    paths.helperPath = "/bin/true";
    return paths;
}

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        path = std::filesystem::temp_directory_path() / "niri-powerctl-gpu-test";
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }

    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

}

TEST_CASE("gpu state from module directory") {
    REQUIRE(niri_powerctl::gpuStateOf(fixturePaths("sys_mod_loaded", "proc_empty")) ==
            niri_powerctl::GpuState::Loaded);
    REQUIRE(niri_powerctl::gpuStateOf(fixturePaths("sys_mod_core", "proc_empty")) ==
            niri_powerctl::GpuState::Partial);
    REQUIRE(niri_powerctl::gpuStateOf(fixturePaths("sys_mod_empty", "proc_empty")) ==
            niri_powerctl::GpuState::Unloaded);
    REQUIRE(niri_powerctl::gpuStateOf(fixturePaths("not_a_sysfs", "proc_empty")) ==
            niri_powerctl::GpuState::Unknown);
}

TEST_CASE("busy pids are found through file descriptors") {
    const auto busy = niri_powerctl::gpuBusyPids(fixturePaths("sys_mod_loaded", "proc_busy"));
    REQUIRE(busy == std::vector<pid_t>{1234});
    REQUIRE(niri_powerctl::gpuBusyPids(fixturePaths("sys_mod_loaded", "proc_empty")).empty());
}

TEST_CASE("module order respects dependencies") {
    REQUIRE(niri_powerctl::unloadOrder() ==
            std::vector<std::string>{"nvidia_drm", "nvidia_uvm", "nvidia_modeset", "nvidia"});
    REQUIRE(niri_powerctl::loadOrder() == std::vector<std::string>{"nvidia_drm", "nvidia_uvm"});
}

TEST_CASE("manual pin is a marker, not a pid") {
    TempDir directory;
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    REQUIRE(niri_powerctl::gpuPinWrite(paths, true).has_value());
    std::ifstream file{paths.pinPath};
    std::string content;
    file >> content;
    REQUIRE(content == "manual");
    REQUIRE(niri_powerctl::gpuPinned(paths));
    REQUIRE(niri_powerctl::gpuPinWrite(paths, false).has_value());
}

TEST_CASE("pin lifecycle") {
    TempDir directory;
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    REQUIRE_FALSE(niri_powerctl::gpuPinned(paths));
    REQUIRE(niri_powerctl::gpuPinWrite(paths, true).has_value());
    REQUIRE(niri_powerctl::gpuPinned(paths));
    REQUIRE(niri_powerctl::gpuPinWrite(paths, false).has_value());
    REQUIRE_FALSE(niri_powerctl::gpuPinned(paths));
}

TEST_CASE("stale pin is ignored") {
    TempDir directory;
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    {
        std::ofstream file{paths.pinPath};
        file << "999999\n";
    }
    REQUIRE_FALSE(niri_powerctl::gpuPinned(paths));
    REQUIRE_FALSE(std::filesystem::exists(paths.pinPath));
}

TEST_CASE("unload is refused when pinned") {
    TempDir directory;
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty", directory.path / "gpu.pin");
    REQUIRE(niri_powerctl::gpuPinWrite(paths, true).has_value());
    const auto result = niri_powerctl::gpuUnload(paths, true);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == niri_powerctl::Error::Busy);
}

TEST_CASE("unload is refused when busy") {
    auto paths = fixturePaths("sys_mod_loaded", "proc_busy");
    const auto result = niri_powerctl::gpuUnload(paths, true);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == niri_powerctl::Error::Busy);
}

TEST_CASE("unload dry run prints the plan") {
    auto paths = fixturePaths("sys_mod_loaded", "proc_empty");
    REQUIRE(niri_powerctl::gpuUnload(paths, true).has_value());
}

TEST_CASE("already unloaded is a no-op") {
    auto paths = fixturePaths("sys_mod_empty", "proc_busy");
    REQUIRE(niri_powerctl::gpuUnload(paths, true).has_value());
}

TEST_CASE("gpu run restores the eco state") {
    TempDir directory;
    const auto systemDir = directory.path / "sys";
    const auto moduleDir = systemDir / "module";
    std::filesystem::create_directories(moduleDir);
    const auto helper = directory.path / "helper";
    {
        std::ofstream file{helper};
        file << "#!/bin/sh\n"
                "case \"$1\" in\n"
                "  gpu-on) mkdir -p \"$SYSDIR/module/nvidia_drm\" ;;\n"
                "  gpu-off) rm -rf \"$SYSDIR/module/nvidia_drm\" ;;\n"
                "esac\n";
    }
    std::filesystem::permissions(helper,
                                 std::filesystem::perms::owner_exec |
                                     std::filesystem::perms::owner_read |
                                     std::filesystem::perms::owner_write);
    setenv("SYSDIR", systemDir.c_str(), 1);
    niri_powerctl::GpuPaths paths;
    paths.sysfsRoot = systemDir;
    paths.procRoot = FIXTURES / "proc_empty";
    paths.pinPath = directory.path / "gpu.pin";
    paths.helperPath = helper;
    const std::vector<std::string> command{"true"};
    const auto result = niri_powerctl::gpuRun(paths, command);
    unsetenv("SYSDIR");
    REQUIRE(result.has_value());
    REQUIRE(*result == 0);
    REQUIRE(niri_powerctl::gpuStateOf(paths) == niri_powerctl::GpuState::Unloaded);
    REQUIRE_FALSE(niri_powerctl::gpuPinned(paths));
}

namespace {

struct GpuTree {
    std::filesystem::path root;
    std::filesystem::path sysfs;
    std::filesystem::path proc;

    GpuTree() {
        root = std::filesystem::temp_directory_path() / "niri-powerctl-gpu-tree";
        std::filesystem::remove_all(root);
        sysfs = root / "sys";
        proc = root / "proc";
        std::filesystem::create_directories(sysfs / "bus/pci/devices/0000:01:00.0");
        std::filesystem::create_directories(sysfs / "class/drm");
        std::filesystem::create_directories(proc);
    }

    ~GpuTree() {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }

    void setAttribute(const std::filesystem::path& device, const char* name, const char* value) {
        std::ofstream file{device / name};
        file << value << "\n";
    }

    void addCard(const char* name, bool bootVga) {
        const auto card = sysfs / "class/drm" / name;
        std::filesystem::create_directories(card);
        std::filesystem::create_symlink(sysfs / "bus/pci/devices/0000:01:00.0", card / "device");
        (void)bootVga;
    }

    niri_powerctl::GpuPaths paths() const {
        niri_powerctl::GpuPaths value;
        value.sysfsRoot = sysfs;
        value.procRoot = proc;
        value.pinPath = root / "pin";
        value.helperPath = "/bin/true";
        return value;
    }
};

}

TEST_CASE("nvidia device is detected through pci and drm links") {
    GpuTree tree;
    const auto device = tree.sysfs / "bus/pci/devices/0000:01:00.0";
    tree.setAttribute(device, "vendor", "0x10de");
    tree.setAttribute(device, "class", "0x030000");
    tree.setAttribute(device, "boot_vga", "0");
    std::filesystem::create_directories(device / "power");
    tree.setAttribute(device / "power", "runtime_status", "active");
    tree.addCard("card1", false);
    tree.addCard("renderD129", false);
    std::filesystem::create_directories(tree.proc / "driver/nvidia/gpus/0000:01:00.0");
    std::ofstream{tree.proc / "driver/nvidia/gpus/0000:01:00.0/power"}
        << "Runtime D3 status:          Not supported\n";

    const auto detected = niri_powerctl::gpuDetect(tree.paths());
    REQUIRE(detected.vendor == niri_powerctl::GpuVendor::Nvidia);
    REQUIRE(detected.mode == niri_powerctl::GpuPowerMode::ModuleUnload);
    REQUIRE(detected.cardNode == "/dev/dri/card1");
    REQUIRE(detected.renderNode == "/dev/dri/renderD129");
    REQUIRE(detected.runtimeStatus == "active");
    REQUIRE_FALSE(detected.runtimeD3);
    REQUIRE(niri_powerctl::gpuDrmNodes(detected) ==
            std::vector<std::string>{"/dev/dri/card1", "/dev/dri/renderD129"});
}

TEST_CASE("runtime d3 switches nvidia to runtime pm") {
    GpuTree tree;
    const auto device = tree.sysfs / "bus/pci/devices/0000:01:00.0";
    tree.setAttribute(device, "vendor", "0x10de");
    tree.setAttribute(device, "class", "0x030000");
    tree.setAttribute(device, "boot_vga", "0");
    std::filesystem::create_directories(device / "power");
    tree.setAttribute(device / "power", "runtime_status", "suspended");
    std::filesystem::create_directories(tree.proc / "driver/nvidia/gpus/0000:01:00.0");
    std::ofstream{tree.proc / "driver/nvidia/gpus/0000:01:00.0/power"}
        << "Runtime D3 status:          Enabled\n";

    const auto detected = niri_powerctl::gpuDetect(tree.paths());
    REQUIRE(detected.runtimeD3);
    REQUIRE(detected.mode == niri_powerctl::GpuPowerMode::RuntimePm);
    REQUIRE(detected.runtimeStatus == "suspended");
}

TEST_CASE("amd device uses runtime pm") {
    GpuTree tree;
    const auto device = tree.sysfs / "bus/pci/devices/0000:01:00.0";
    tree.setAttribute(device, "vendor", "0x1002");
    tree.setAttribute(device, "class", "0x030000");
    tree.setAttribute(device, "boot_vga", "0");
    std::filesystem::create_directories(device / "power");
    tree.setAttribute(device / "power", "runtime_status", "active");

    const auto detected = niri_powerctl::gpuDetect(tree.paths());
    REQUIRE(detected.vendor == niri_powerctl::GpuVendor::Amd);
    REQUIRE(detected.mode == niri_powerctl::GpuPowerMode::RuntimePm);
}

TEST_CASE("integrated gpu is ignored") {
    GpuTree tree;
    const auto device = tree.sysfs / "bus/pci/devices/0000:01:00.0";
    tree.setAttribute(device, "vendor", "0x8086");
    tree.setAttribute(device, "class", "0x030000");
    tree.setAttribute(device, "boot_vga", "1");

    const auto detected = niri_powerctl::gpuDetect(tree.paths());
    REQUIRE(detected.vendor == niri_powerctl::GpuVendor::None);
}

TEST_CASE("eco include uses detected nodes") {
    const std::vector<std::string> nodes{"/dev/dri/card2", "/dev/dri/renderD130"};
    REQUIRE(niri_powerctl::sessionContent(true, nodes) ==
            "// managed by niri-powerctl: eco\n"
            "debug {\n"
            "    ignore-drm-device \"/dev/dri/card2\"\n"
            "    ignore-drm-device \"/dev/dri/renderD130\"\n"
            "}\n");
}
