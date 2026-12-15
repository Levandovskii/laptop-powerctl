#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include "laptop-powerctl/acpi.hpp"
#include "laptop-powerctl/paths.hpp"
#include "laptop-powerctl/pm.hpp"
#include "laptop-powerctl/sysfs.hpp"

namespace {

const std::filesystem::path FIXTURES{"tests/fixtures"};

const laptop_powerctl::Config& defaults() {
    static const auto config = laptop_powerctl::loadConfig({}).value();
    return config;
}

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        const std::string pattern{
            (std::filesystem::temp_directory_path() / "laptop-powerctl-pm-XXXXXX").string()};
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

std::filesystem::path copyFixture(const TempDir& directory, std::string_view name) {
    const auto target = directory.path / name;
    std::filesystem::copy(FIXTURES / name,
                          target,
                          std::filesystem::copy_options::recursive |
                              std::filesystem::copy_options::copy_symlinks);
    return target;
}

struct PathGuard {
    bool hadValue{false};
    std::string saved;

    explicit PathGuard(const std::filesystem::path& value) {
        if (const char* current = std::getenv("PATH"); current != nullptr) {
            hadValue = true;
            saved = current;
        }
        setenv("PATH", value.c_str(), 1);
    }

    ~PathGuard() {
        if (hadValue)
            setenv("PATH", saved.c_str(), 1);
        else
            unsetenv("PATH");
    }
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
};

void writeScript(const std::filesystem::path& path, const std::string& body) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file{path};
    file << "#!/bin/sh\n" << body;
    file.close();
    ::chmod(path.c_str(), 0755);
}

std::string readFile(const std::filesystem::path& path) {
    std::ifstream file{path};
    return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

void writeFile(const std::filesystem::path& path, std::string_view text) {
    std::ofstream file{path, std::ios::binary | std::ios::trunc};
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
}

bool waitForContent(const std::filesystem::path& path,
                    std::string_view needle,
                    const std::stop_token& token) {
    for (int attempt = 0; attempt < 600; ++attempt) {
        if (readFile(path).contains(needle))
            return true;
        if (token.stop_requested())
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    return false;
}

}

TEST_CASE("acpi path grammar") {
    REQUIRE(laptop_powerctl::acpiPathValid("\\_SB_.PC00.PEG1.PEGP"));
    REQUIRE(laptop_powerctl::acpiPathValid("\\_SB_.PCI0"));
    REQUIRE_FALSE(laptop_powerctl::acpiPathValid("_SB_.PC00.PEG1.PEGP"));
    REQUIRE_FALSE(laptop_powerctl::acpiPathValid("\\_SB_.PC000.PEGP"));
    REQUIRE_FALSE(laptop_powerctl::acpiPathValid(""));
    REQUIRE_FALSE(laptop_powerctl::acpiPathValid("\\"));
    REQUIRE_FALSE(laptop_powerctl::acpiPathValid("\\_SB_.PC00.PEG1.PE GP"));
    REQUIRE_FALSE(laptop_powerctl::acpiPathValid("\\_SB_.PC00.PEG1.PEGP._OFF()"));
    REQUIRE_FALSE(laptop_powerctl::acpiPathValid("\\_SB_.PC00.PEG1.PEGP)"));
    REQUIRE_FALSE(laptop_powerctl::acpiPathValid("\\_SB_.PC00,PEGP"));
    REQUIRE_FALSE(laptop_powerctl::acpiPathValid("\\_SB_.PC00..PEGP"));
    REQUIRE_FALSE(laptop_powerctl::acpiPathValid("\\" + std::string(65, 'A')));
}

TEST_CASE("acpi call availability follows the proc root") {
    laptop_powerctl::GpuPaths paths;
    paths.procRoot = "tests/fixtures/proc_acpi";
    REQUIRE(laptop_powerctl::acpiCallAvailable(paths));
    paths.procRoot = "tests/fixtures/proc_empty";
    REQUIRE_FALSE(laptop_powerctl::acpiCallAvailable(paths));
}

TEST_CASE("acpi call ensure does not load a present module") {
    laptop_powerctl::GpuPaths paths;
    paths.procRoot = "tests/fixtures/proc_acpi";
    paths.modprobePath = "tests/fixtures/no_such_modprobe";

    REQUIRE(laptop_powerctl::acpiCallEnsure(paths).has_value());
}

TEST_CASE("acpi call ensure reports an unavailable module") {
    laptop_powerctl::GpuPaths paths;
    paths.procRoot = "tests/fixtures/proc_empty";
    paths.modprobePath = "tests/fixtures/no_such_modprobe";

    const auto result = laptop_powerctl::acpiCallEnsure(paths);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
}

TEST_CASE("acpi call ensure loads the module through modprobe") {
    const TempDir dir;
    const auto log = dir.path / "modprobe.log";
    writeScript(dir.path / "modprobe", "printf '%s\\n' \"$*\" >> \"$MODPROBE_LOG\"\nexit 0\n");
    std::filesystem::create_directories(dir.path / "proc");
    laptop_powerctl::GpuPaths paths;
    paths.procRoot = dir.path / "proc";
    paths.modprobePath = dir.path / "modprobe";
    const EnvGuard logGuard{"MODPROBE_LOG", log.string()};

    REQUIRE_FALSE(laptop_powerctl::acpiCallEnsure(paths).has_value());
    REQUIRE(readFile(log) == "acpi_call\n");
}

TEST_CASE("acpi call accepts a successful result") {
    const TempDir dir;
    const auto proc = copyFixture(dir, "proc_acpi");
    laptop_powerctl::GpuPaths paths;
    paths.procRoot = proc;
    const auto call = proc / "acpi/call";
    writeFile(call, "0x0\n");

    REQUIRE(laptop_powerctl::acpiCall(paths, "\\_SB_.PC00.PEG1.PEGP", "._OFF").has_value());
    REQUIRE(readFile(call) == "0x0\n\\_SB_.PC00.PEG1.PEGP._OFF");
}

TEST_CASE("acpi call accepts the exact success codes") {
    const TempDir dir;
    const auto proc = copyFixture(dir, "proc_acpi");
    laptop_powerctl::GpuPaths paths;
    paths.procRoot = proc;
    const auto call = proc / "acpi/call";
    for (const std::string result : {"0x0\n", "0x00\n", "0x02\n"}) {
        writeFile(call, result);
        REQUIRE(laptop_powerctl::acpiCall(paths, "\\_SB_.PC00.PEG1.PEGP", "._OFF").has_value());
    }
}

TEST_CASE("acpi call rejects an unexpected result code") {
    const TempDir dir;
    const auto proc = copyFixture(dir, "proc_acpi");
    laptop_powerctl::GpuPaths paths;
    paths.procRoot = proc;
    const auto call = proc / "acpi/call";
    writeFile(call, "0x09\n");
    const auto result = laptop_powerctl::acpiCall(paths, "\\_SB_.PC00.PEG1.PEGP", "._OFF");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
}

TEST_CASE("acpi call reports firmware failures") {
    const TempDir dir;
    const auto proc = copyFixture(dir, "proc_acpi");
    laptop_powerctl::GpuPaths paths;
    paths.procRoot = proc;
    const auto call = proc / "acpi/call";

    {
        writeFile(call, "Error: AE_NOT_FOUND\n");
        const auto result = laptop_powerctl::acpiCall(paths, "\\_SB_.PC00.PEG1.PEGP", "._OFF");
        REQUIRE_FALSE(result.has_value());
        REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
    }
    {
        writeFile(call, "0x1 the cat walked on the keyboard\n");
        const auto result = laptop_powerctl::acpiCall(paths, "\\_SB_.PC00.PEG1.PEGP", "._OFF");
        REQUIRE_FALSE(result.has_value());
        REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
    }
    {
        writeFile(call, "0x0\nError: mixed result\n");
        const auto result = laptop_powerctl::acpiCall(paths, "\\_SB_.PC00.PEG1.PEGP", "._OFF");
        REQUIRE_FALSE(result.has_value());
        REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
    }
}

TEST_CASE("acpi call appends the request verbatim") {
    const TempDir dir;
    const auto proc = copyFixture(dir, "proc_acpi");
    laptop_powerctl::GpuPaths paths;
    paths.procRoot = proc;
    const auto call = proc / "acpi/call";
    writeFile(call, "");

    (void)laptop_powerctl::acpiCall(paths, "\\_SB_.PC00.PEG1.PEGP", "._OFF");
    REQUIRE(readFile(call) == "\\_SB_.PC00.PEG1.PEGP._OFF");
}

TEST_CASE("acpi call without the proc node is an io error") {
    laptop_powerctl::GpuPaths paths;
    paths.procRoot = "tests/fixtures/proc_empty";
    const auto result = laptop_powerctl::acpiCall(paths, "\\_SB_.PC00.PEG1.PEGP", "._OFF");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Io);
}

TEST_CASE("pm values per source") {
    using laptop_powerctl::PowerSource;
    REQUIRE(laptop_powerctl::pmValueFor("audio_power_save", defaults(), PowerSource::Ac) == "0");
    REQUIRE(laptop_powerctl::pmValueFor("audio_power_save", defaults(), PowerSource::Battery) ==
            "1");
    REQUIRE_FALSE(laptop_powerctl::pmValueFor("wifi_power_save", defaults(), PowerSource::Battery));
    REQUIRE(laptop_powerctl::pmValueFor("usb_charging", defaults(), PowerSource::Battery) == "0");
    REQUIRE(laptop_powerctl::pmValueFor("usb_charging", defaults(), PowerSource::Ac) == "1");
    REQUIRE_FALSE(laptop_powerctl::pmValueFor("usb_autosuspend", defaults(), PowerSource::Battery));
    REQUIRE_FALSE(laptop_powerctl::pmValueFor("unknown", defaults(), PowerSource::Ac));
}

TEST_CASE("pm values honour config flags") {
    auto config = defaults();
    config.wifiPowerSave = true;
    config.usbAutosuspend = true;
    REQUIRE(laptop_powerctl::pmValueFor(
                "wifi_power_save", config, laptop_powerctl::PowerSource::Battery) == "Y");
    REQUIRE(laptop_powerctl::pmValueFor(
                "wifi_power_save", config, laptop_powerctl::PowerSource::Ac) == "N");
    REQUIRE(laptop_powerctl::pmValueFor(
                "usb_autosuspend", config, laptop_powerctl::PowerSource::Battery) == "auto");
    REQUIRE(laptop_powerctl::pmValueFor(
                "usb_autosuspend", config, laptop_powerctl::PowerSource::Ac) == "on");
}

TEST_CASE("pm value validation") {
    REQUIRE(laptop_powerctl::pmValueAllowed("audio_power_save", "1"));
    REQUIRE_FALSE(laptop_powerctl::pmValueAllowed("audio_power_save", "10"));
    REQUIRE_FALSE(laptop_powerctl::pmValueAllowed("audio_power_save", "abc"));
    REQUIRE(laptop_powerctl::pmValueAllowed("wifi_power_save", "Y"));
    REQUIRE_FALSE(laptop_powerctl::pmValueAllowed("wifi_power_save", "y"));
    REQUIRE(laptop_powerctl::pmValueAllowed("usb_charging", "0"));
    REQUIRE_FALSE(laptop_powerctl::pmValueAllowed("usb_charging", "2"));
    REQUIRE(laptop_powerctl::pmValueAllowed("usb_autosuspend", "auto"));
    REQUIRE_FALSE(laptop_powerctl::pmValueAllowed("usb_autosuspend", "off"));
    REQUIRE_FALSE(laptop_powerctl::pmValueAllowed("unknown", "1"));
}

TEST_CASE("pm knobs table") {
    const auto knobs = laptop_powerctl::pmKnobs();
    REQUIRE(knobs.size() == 3);
    REQUIRE(knobs[0].key == "audio_power_save");
    REQUIRE(knobs[1].key == "wifi_power_save");
    REQUIRE(knobs[2].key == "usb_charging");
}

TEST_CASE("knob availability follows sysfs") {
    REQUIRE(laptop_powerctl::pmKnobAvailable("tests/fixtures/sys_pm", "audio_power_save"));
    REQUIRE_FALSE(laptop_powerctl::pmKnobAvailable("tests/fixtures/sys_pm", "usb_charging"));
    REQUIRE_FALSE(laptop_powerctl::pmKnobAvailable("tests/fixtures/sys_pm", "unknown"));
}

TEST_CASE("helper executable honours the override") {
    setenv("LAPTOP_POWERCTL_HELPER", "/tmp/custom-helper", 1);
    REQUIRE(laptop_powerctl::helperExecutable() == "/tmp/custom-helper");
    unsetenv("LAPTOP_POWERCTL_HELPER");
    const auto helper = laptop_powerctl::helperExecutable();
    REQUIRE(helper.filename() == "laptop-powerctl-helper");
    REQUIRE_FALSE(helper.parent_path().empty());
}

TEST_CASE("helper profile set validates the name") {
    REQUIRE_FALSE(laptop_powerctl::helperProfileSet("turbo").has_value());
    REQUIRE(laptop_powerctl::helperProfileSet("turbo").error() == laptop_powerctl::Error::Invalid);
}

TEST_CASE("helper pm set rejects bad values") {
    const auto result =
        laptop_powerctl::helperPmSet("tests/fixtures/sys_pm", "audio_power_save", "9x");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Invalid);
}

TEST_CASE("helper pm set writes an existing knob") {
    const TempDir dir;
    const auto sys = copyFixture(dir, "sys_pm");
    REQUIRE(laptop_powerctl::helperPmSet(sys, "audio_power_save", "1").has_value());
    const auto value =
        laptop_powerctl::readSysfs(sys, "module/snd_hda_intel/parameters/power_save");
    REQUIRE(value.has_value());
    REQUIRE(*value == "1");
}

TEST_CASE("helper profile set calls powerprofilesctl") {
    const TempDir dir;
    const auto log = dir.path / "ppd.log";
    writeScript(dir.path / "bin" / "powerprofilesctl",
                "printf '%s\\n' \"$*\" >> \"$PPD_LOG\"\nexit 0\n");
    const PathGuard path{dir.path / "bin"};
    const EnvGuard logGuard{"PPD_LOG", log.string()};

    REQUIRE(laptop_powerctl::helperProfileSet("balanced").has_value());
    REQUIRE(readFile(log) == "set balanced\n");
    REQUIRE_FALSE(laptop_powerctl::helperProfileSet("turbo").has_value());
    REQUIRE(readFile(log) == "set balanced\n");
}

TEST_CASE("helper ppd action calls powerprofilesctl") {
    const TempDir dir;
    const auto log = dir.path / "ppd.log";
    writeScript(dir.path / "bin" / "powerprofilesctl",
                "printf '%s\\n' \"$*\" >> \"$PPD_LOG\"\nexit 0\n");
    const PathGuard path{dir.path / "bin"};
    const EnvGuard logGuard{"PPD_LOG", log.string()};

    REQUIRE(laptop_powerctl::helperPpdAction("trickle_charge", true).has_value());
    REQUIRE(readFile(log) == "configure-action --enable trickle_charge\n");
    REQUIRE_FALSE(laptop_powerctl::helperPpdAction("bad name", true).has_value());
    REQUIRE(readFile(log) == "configure-action --enable trickle_charge\n");
}

TEST_CASE("helper runtime pm writes the pci control file") {
    const TempDir dir;
    const auto root = dir.path / "sys";
    const auto device = root / "bus/pci/devices/0000:01:00.0";
    std::filesystem::create_directories(device / "power");
    {
        std::ofstream{device / "vendor"} << "0x10de\n";
        std::ofstream{device / "class"} << "0x030000\n";
        std::ofstream{device / "boot_vga"} << "0\n";
        std::ofstream{device / "power/control"} << "on\n";
    }
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = root;

    REQUIRE(laptop_powerctl::helperGpuRuntimePm(paths, true).has_value());
    auto value = laptop_powerctl::readSysfs(root, "bus/pci/devices/0000:01:00.0/power/control");
    REQUIRE(value.has_value());
    REQUIRE(*value == "auto");
    REQUIRE(laptop_powerctl::helperGpuRuntimePm(paths, false).has_value());
    value = laptop_powerctl::readSysfs(root, "bus/pci/devices/0000:01:00.0/power/control");
    REQUIRE(value.has_value());
    REQUIRE(*value == "on");
}

TEST_CASE("helper runtime pm clears a stale gpu off record") {
    const TempDir dir;
    const auto root = dir.path / "sys";
    const auto device = root / "bus/pci/devices/0000:01:00.0";
    std::filesystem::create_directories(device / "power");
    writeFile(device / "vendor", "0x10de\n");
    writeFile(device / "class", "0x030000\n");
    writeFile(device / "boot_vga", "0\n");
    writeFile(device / "power/control", "auto\n");
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = root;
    paths.runDir = dir.path / "run";
    const auto record = paths.runDir / "gpu-off";
    writeFile(record, "stale\n");

    REQUIRE(laptop_powerctl::helperGpuRuntimePm(paths, false).has_value());
    REQUIRE(readFile(device / "power/control") == "on");
    REQUIRE_FALSE(std::filesystem::exists(record));

    writeFile(record, "stale\n");
    REQUIRE(laptop_powerctl::helperGpuRuntimePm(paths, true).has_value());
    REQUIRE(readFile(device / "power/control") == "auto");
    REQUIRE_FALSE(std::filesystem::exists(record));
}

TEST_CASE("gpu wake resumes a runtime-suspended device") {
    const TempDir dir;
    const auto root = dir.path / "sys";
    const auto device = root / "bus/pci/devices/0000:01:00.0";
    std::filesystem::create_directories(device / "power");
    writeFile(device / "power/control", "auto\n");
    writeFile(device / "power_state", "D3cold\n");
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = root;
    laptop_powerctl::GpuDevice gpu;
    gpu.pciPath = device;
    const auto control = device / "power/control";
    const auto state = device / "power_state";

    std::jthread responder{[&](std::stop_token token) {
        if (!waitForContent(control, "on", token))
            return;
        writeFile(state, "D0\n");
    }};

    REQUIRE(laptop_powerctl::gpuWakeToD0(paths, gpu).has_value());
    responder.request_stop();
    responder.join();
    REQUIRE(readFile(control) == "on");
    REQUIRE(readFile(state) == "D0\n");
}

TEST_CASE("gpu wake fails when the device does not resume") {
    const TempDir dir;
    const auto root = dir.path / "sys";
    const auto device = root / "bus/pci/devices/0000:01:00.0";
    std::filesystem::create_directories(device / "power");
    writeFile(device / "power/control", "auto\n");
    writeFile(device / "power_state", "D3cold\n");
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = root;
    laptop_powerctl::GpuDevice gpu;
    gpu.pciPath = device;

    const auto result = laptop_powerctl::gpuWakeToD0(paths, gpu);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Unsupported);
    REQUIRE(readFile(device / "power/control") == "auto");
    REQUIRE(readFile(device / "power_state") == "D3cold\n");
}

TEST_CASE("gpu wake reports a missing control file as io") {
    const TempDir dir;
    const auto root = dir.path / "sys";
    const auto device = root / "bus/pci/devices/0000:01:00.0";
    std::filesystem::create_directories(device / "power");
    writeFile(device / "power_state", "D3cold\n");
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = root;
    laptop_powerctl::GpuDevice gpu;
    gpu.pciPath = device;

    const auto result = laptop_powerctl::gpuWakeToD0(paths, gpu);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Io);
}

TEST_CASE("helper usb autosuspend writes every usb control file") {
    const TempDir dir;
    const auto root = dir.path / "sys";
    const auto control = root / "bus/usb/devices/1-1/power/control";
    std::filesystem::create_directories(control.parent_path());
    {
        std::ofstream{control} << "on\n";
    }
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = root;
    paths.runDir = dir.path / "run";

    REQUIRE(laptop_powerctl::helperUsbAutosuspend(paths, true).has_value());
    auto value = laptop_powerctl::readSysfs(root, "bus/usb/devices/1-1/power/control");
    REQUIRE(value.has_value());
    REQUIRE(*value == "auto");
    REQUIRE(readFile(paths.runDir / "usb-autosuspend") == "auto");
    REQUIRE(laptop_powerctl::helperUsbAutosuspend(paths, false).has_value());
    value = laptop_powerctl::readSysfs(root, "bus/usb/devices/1-1/power/control");
    REQUIRE(value.has_value());
    REQUIRE(*value == "on");
    REQUIRE(readFile(paths.runDir / "usb-autosuspend") == "on");
}

TEST_CASE("helper usb autosuspend skips a device without a control file") {
    const TempDir dir;
    const auto root = dir.path / "sys";
    const auto control = root / "bus/usb/devices/1-1/power/control";
    std::filesystem::create_directories(control.parent_path());
    {
        std::ofstream{control} << "on\n";
    }
    std::filesystem::create_directories(root / "bus/usb/devices/1-2");
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = root;
    paths.runDir = dir.path / "run";

    REQUIRE(laptop_powerctl::helperUsbAutosuspend(paths, true).has_value());
    const auto value = laptop_powerctl::readSysfs(root, "bus/usb/devices/1-1/power/control");
    REQUIRE(value.has_value());
    REQUIRE(*value == "auto");
    REQUIRE(readFile(paths.runDir / "usb-autosuspend") == "auto");
}

TEST_CASE("helper usb autosuspend reports a real write failure") {
    const TempDir dir;
    const auto root = dir.path / "sys";
    const auto control = root / "bus/usb/devices/1-1/power/control";
    std::filesystem::create_directories(control.parent_path());
    std::filesystem::create_symlink("/dev/full", control);
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = root;
    paths.runDir = dir.path / "run";

    const auto result = laptop_powerctl::helperUsbAutosuspend(paths, true);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Io);
    REQUIRE(readFile(paths.runDir / "usb-autosuspend") == "auto");
}

TEST_CASE("helper usb autosuspend succeeds without a usb devices directory") {
    const TempDir dir;
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = dir.path / "sys";
    paths.runDir = dir.path / "run";
    std::filesystem::create_directories(paths.sysfsRoot);

    REQUIRE(laptop_powerctl::helperUsbAutosuspend(paths, true).has_value());
    REQUIRE_FALSE(std::filesystem::exists(paths.runDir / "usb-autosuspend"));
}

TEST_CASE("helper usb autosuspend reports a directory open error") {
    const TempDir dir;
    const auto root = dir.path / "sys";
    std::filesystem::create_directories(root / "bus/usb");
    writeFile(root / "bus/usb/devices", "not a directory\n");
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = root;
    paths.runDir = dir.path / "run";

    const auto result = laptop_powerctl::helperUsbAutosuspend(paths, true);
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Io);
    REQUIRE_FALSE(std::filesystem::exists(paths.runDir / "usb-autosuspend"));
}

TEST_CASE("helper usb autosuspend device applies the recorded value") {
    const TempDir dir;
    const auto root = dir.path / "sys";
    const auto control = root / "bus/usb/devices/1-1/power/control";
    std::filesystem::create_directories(control.parent_path());
    writeFile(control, "on\n");
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = root;
    paths.runDir = dir.path / "run";
    std::filesystem::create_directories(paths.runDir);

    writeFile(paths.runDir / "usb-autosuspend", "auto");
    REQUIRE(laptop_powerctl::helperUsbAutosuspendDevice(paths, "1-1").has_value());
    REQUIRE(readFile(control) == "auto");

    writeFile(paths.runDir / "usb-autosuspend", "on");
    REQUIRE(laptop_powerctl::helperUsbAutosuspendDevice(paths, "1-1").has_value());
    REQUIRE(readFile(control) == "on");
}

TEST_CASE("helper usb autosuspend device without state does nothing") {
    const TempDir dir;
    const auto root = dir.path / "sys";
    const auto control = root / "bus/usb/devices/1-1/power/control";
    std::filesystem::create_directories(control.parent_path());
    writeFile(control, "on\n");
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = root;
    paths.runDir = dir.path / "run";

    REQUIRE(laptop_powerctl::helperUsbAutosuspendDevice(paths, "1-1").has_value());
    REQUIRE(readFile(control) == "on\n");
}

TEST_CASE("helper usb autosuspend device ignores an invalid state") {
    const TempDir dir;
    const auto root = dir.path / "sys";
    const auto control = root / "bus/usb/devices/1-1/power/control";
    std::filesystem::create_directories(control.parent_path());
    writeFile(control, "on\n");
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = root;
    paths.runDir = dir.path / "run";
    std::filesystem::create_directories(paths.runDir);
    writeFile(paths.runDir / "usb-autosuspend", "off");

    REQUIRE(laptop_powerctl::helperUsbAutosuspendDevice(paths, "1-1").has_value());
    REQUIRE(readFile(control) == "on\n");
}

TEST_CASE("helper usb autosuspend device rejects a path in the name") {
    const TempDir dir;
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = dir.path / "sys";
    paths.runDir = dir.path / "run";

    const auto result = laptop_powerctl::helperUsbAutosuspendDevice(paths, "../etc/shadow");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == laptop_powerctl::Error::Invalid);
    for (const auto* name : {".", "..", ".hidden"}) {
        const auto rejected = laptop_powerctl::helperUsbAutosuspendDevice(paths, name);
        REQUIRE_FALSE(rejected.has_value());
        REQUIRE(rejected.error() == laptop_powerctl::Error::Invalid);
    }
}

TEST_CASE("helper usb autosuspend device tolerates a vanished device") {
    const TempDir dir;
    const auto root = dir.path / "sys";
    std::filesystem::create_directories(root / "bus/usb/devices/1-2");
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = root;
    paths.runDir = dir.path / "run";
    std::filesystem::create_directories(paths.runDir);
    writeFile(paths.runDir / "usb-autosuspend", "auto");

    REQUIRE(laptop_powerctl::helperUsbAutosuspendDevice(paths, "1-1").has_value());
}

TEST_CASE("helper usb autosuspend clear removes the recorded value") {
    const TempDir dir;
    laptop_powerctl::GpuPaths paths;
    paths.sysfsRoot = dir.path / "sys";
    paths.runDir = dir.path / "run";
    std::filesystem::create_directories(paths.runDir);
    writeFile(paths.runDir / "usb-autosuspend", "auto");

    REQUIRE(laptop_powerctl::helperUsbAutosuspendClear(paths).has_value());
    REQUIRE_FALSE(std::filesystem::exists(paths.runDir / "usb-autosuspend"));
    REQUIRE(laptop_powerctl::helperUsbAutosuspendClear(paths).has_value());
}
