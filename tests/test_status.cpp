#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

#include "laptop-powerctl/status.hpp"

namespace {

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

std::filesystem::path makeTempDir() {
    const std::string pattern{
        (std::filesystem::temp_directory_path() / "laptop-powerctl-status-XXXXXX").string()};
    std::vector<char> buffer{pattern.begin(), pattern.end()};
    buffer.push_back('\0');
    if (::mkdtemp(buffer.data()) == nullptr)
        throw std::runtime_error{"mkdtemp failed"};
    return std::filesystem::path{buffer.data()};
}

std::string originalPath() {
    const char* path = std::getenv("PATH");
    return path != nullptr ? path : "";
}

struct StatusEnv {
    std::filesystem::path dir;
    EnvGuard procRoot;
    EnvGuard devRoot;
    EnvGuard helper;
    EnvGuard systemConfig;
    EnvGuard path;

    StatusEnv()
        : dir{makeTempDir()}, procRoot{"LAPTOP_POWERCTL_PROC_ROOT", "tests/fixtures/proc_empty"},
          devRoot{"LAPTOP_POWERCTL_DEV_ROOT", "tests/fixtures/dev_empty"},
          helper{"LAPTOP_POWERCTL_HELPER", "/bin/true"},
          systemConfig{"LAPTOP_POWERCTL_SYSTEM_CONFIG", "/nonexistent/laptop-powerctl.conf"},
          path{"PATH", dir.string() + ":" + originalPath()} {
        const auto ppd = dir / "powerprofilesctl";
        std::ofstream file{ppd, std::ios::binary};
        file << "#!/bin/sh\n"
                "if [ \"$1\" = get ]; then echo balanced; fi\n"
                "exit 0\n";
        file.close();
        ::chmod(ppd.c_str(), 0755);
    }

    ~StatusEnv() {
        std::error_code error;
        std::filesystem::remove_all(dir, error);
    }

    StatusEnv(const StatusEnv&) = delete;
    StatusEnv& operator=(const StatusEnv&) = delete;
};

std::string captureStatus(const std::filesystem::path& sysfsRoot,
                          const laptop_powerctl::Config& config,
                          bool json) {
    const StatusEnv environment;
    const auto path = std::filesystem::temp_directory_path() /
                      ("laptop-powerctl-status-" + std::to_string(::getpid()) + ".json");
    std::fflush(stdout);
    const int saved = ::dup(STDOUT_FILENO);
    const int descriptor = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (descriptor >= 0) {
        ::dup2(descriptor, STDOUT_FILENO);
        ::close(descriptor);
    }
    unsetenv("NIRI_SOCKET");
    const auto result = laptop_powerctl::printStatus(sysfsRoot, config, json);
    std::fflush(stdout);
    if (saved >= 0) {
        ::dup2(saved, STDOUT_FILENO);
        ::close(saved);
    }
    REQUIRE(descriptor >= 0);
    REQUIRE(result.has_value());
    std::ifstream file{path};
    const std::string text{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    std::error_code error;
    std::filesystem::remove(path, error);
    return text;
}

std::string captureStatusJson(const std::filesystem::path& sysfsRoot) {
    return captureStatus(sysfsRoot, laptop_powerctl::Config{}, true);
}

struct TempTree {
    std::filesystem::path path;

    explicit TempTree(std::string_view name)
        : path{std::filesystem::temp_directory_path() /
               ("laptop-powerctl-" + std::string{name} + "-" + std::to_string(::getpid()))} {
        std::error_code error;
        std::filesystem::remove_all(path, error);
        std::filesystem::create_directories(path);
    }

    ~TempTree() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    TempTree(const TempTree&) = delete;
    TempTree& operator=(const TempTree&) = delete;
};

void writeAttribute(const std::filesystem::path& root,
                    const std::string& relative,
                    const std::string& value) {
    const auto path = root / relative;
    std::filesystem::create_directories(path.parent_path());
    std::ofstream{path, std::ios::trunc} << value << '\n';
}

}

TEST_CASE("active charge type is read from the bracket") {
    REQUIRE(laptop_powerctl::activeChargeType("Fast [Standard] Long_Life") == "Standard");
    REQUIRE(laptop_powerctl::activeChargeType("[Long_Life] Fast") == "Long_Life");
    REQUIRE(laptop_powerctl::activeChargeType("Standard") == "Standard");
    REQUIRE_FALSE(laptop_powerctl::activeChargeType(""));
    REQUIRE_FALSE(laptop_powerctl::activeChargeType("Fast [broken"));
}

TEST_CASE("status finds AC and battery supplies by type") {
    const auto text = captureStatusJson("tests/fixtures/sys_type");
    REQUIRE(text.find("\"source\":\"ac\"") != std::string::npos);
    REQUIRE(text.find("\"capacity\":77") != std::string::npos);
    REQUIRE(text.find("\"state\":\"Discharging\"") != std::string::npos);
}

TEST_CASE("status finds a battery source through the supply type") {
    const auto text = captureStatusJson("tests/fixtures/sys_type_bat");
    REQUIRE(text.find("\"source\":\"battery\"") != std::string::npos);
    REQUIRE(text.find("\"capacity\":42") != std::string::npos);
}

TEST_CASE("status reports the gpu power state and method") {
    const auto text = captureStatusJson("tests/fixtures/sys_type");
    REQUIRE(text.find("\"gpu\":{\"state\":\"none\",\"power\":\"unknown\",\"draw_w\":null,"
                      "\"method\":\"none\"}") != std::string::npos);
    REQUIRE(text.find("\"power_state\"") == std::string::npos);
}

TEST_CASE("human status hides the sysfs charge type") {
    const auto text = captureStatus("tests/fixtures/sys_type", laptop_powerctl::Config{}, false);
    REQUIRE(text.find("charge_type") == std::string::npos);
}

TEST_CASE("human status merges the gpu state, power and method") {
    auto config = laptop_powerctl::Config{};
    config.gpuOffMethod = "acpi";
    const auto text = captureStatus("tests/fixtures/sys_gpu_unloaded", config, false);
    REQUIRE(text.find("gpu: ") != std::string::npos);
    REQUIRE(text.find("  ├── state: D3cold") != std::string::npos);
    REQUIRE(text.find("  ├── power: off") != std::string::npos);
    REQUIRE(text.find("  └── method: acpi") != std::string::npos);
    REQUIRE(text.find("(D3cold, method acpi)") == std::string::npos);
    REQUIRE(text.find("power_state:") == std::string::npos);
    REQUIRE(text.find("\nmethod:") == std::string::npos);
}

TEST_CASE("battery power is read from power_now") {
    const auto json = captureStatusJson("tests/fixtures/sys_power_now");
    REQUIRE(json.find("\"power_w\":22.5") != std::string::npos);
    REQUIRE(json.find("\"charging\":false") != std::string::npos);
    REQUIRE(json.find("\"cpu_w\":null") != std::string::npos);
    const auto text =
        captureStatus("tests/fixtures/sys_power_now", laptop_powerctl::Config{}, false);
    REQUIRE(text.find("power: 22.5 W") != std::string::npos);
    REQUIRE(text.find("cpu:") == std::string::npos);
}

TEST_CASE("battery power falls back to current and voltage") {
    const auto json = captureStatusJson("tests/fixtures/sys_power_current");
    REQUIRE(json.find("\"power_w\":22.0") != std::string::npos);
    const auto text =
        captureStatus("tests/fixtures/sys_power_current", laptop_powerctl::Config{}, false);
    REQUIRE(text.find("power: 22.0 W") != std::string::npos);
}

TEST_CASE("status json marks a charging battery") {
    TempTree tree{"charging"};
    writeAttribute(tree.path, "class/power_supply/BAT0/type", "Battery");
    writeAttribute(tree.path, "class/power_supply/BAT0/capacity", "60");
    writeAttribute(tree.path, "class/power_supply/BAT0/status", "Charging");
    writeAttribute(tree.path, "class/power_supply/BAT0/power_now", "30000000");

    const auto json = captureStatusJson(tree.path);
    REQUIRE(json.find("\"power_w\":30.0") != std::string::npos);
    REQUIRE(json.find("\"charging\":true") != std::string::npos);
}

TEST_CASE("battery power is unknown without energy attributes") {
    const auto json = captureStatusJson("tests/fixtures/sys_power_none");
    REQUIRE(json.find("\"power_w\":null") != std::string::npos);
    const auto text =
        captureStatus("tests/fixtures/sys_power_none", laptop_powerctl::Config{}, false);
    REQUIRE(text.find("power: unknown") != std::string::npos);
}

TEST_CASE("the battery is selected by type and not by name") {
    TempTree tree{"battery-type"};
    writeAttribute(tree.path, "class/power_supply/BAT0/type", "Mains");
    writeAttribute(tree.path, "class/power_supply/BAT0/online", "1");
    writeAttribute(tree.path, "class/power_supply/ODDNAME/type", "Battery");
    writeAttribute(tree.path, "class/power_supply/ODDNAME/power_now", "3000000");

    const auto json = captureStatusJson(tree.path);
    REQUIRE(json.find("\"power_w\":3.0") != std::string::npos);
}

TEST_CASE("no powercap tree hides the cpu child") {
    TempTree tree{"no-rapl"};
    const auto text = captureStatus(tree.path, laptop_powerctl::Config{}, false);
    REQUIRE(text.find("cpu:") == std::string::npos);
    const auto json = captureStatusJson(tree.path);
    REQUIRE(json.find("\"cpu_w\":null") != std::string::npos);
}
