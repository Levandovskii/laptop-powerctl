#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

#include "laptop-powerctl/config.hpp"

namespace {

const std::filesystem::path FIXTURES{"tests/fixtures"};

}

TEST_CASE("config defaults") {
    const auto config = laptop_powerctl::loadConfig({"/nonexistent/laptop-powerctl.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->acProfile == "balanced");
    REQUIRE(config->batteryProfile == "power-saver");
    REQUIRE(config->hookTimeout == 10);
    REQUIRE(config->pollIntervalMs == 2000);
    REQUIRE(config->acGpu == "keep");
    REQUIRE(config->batteryGpu == "keep");
    REQUIRE(config->gpuOffMethod == "auto");
}

TEST_CASE("gpu keys are parsed") {
    const auto config = laptop_powerctl::loadConfig({FIXTURES / "gpu.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->acGpu == "on");
    REQUIRE(config->batteryGpu == "off");
    REQUIRE(config->gpuOffMethod == "acpi");
    REQUIRE(config->origins.at("AC_GPU") == (FIXTURES / "gpu.conf").string());
    REQUIRE(config->origins.at("GPU_OFF_METHOD") == (FIXTURES / "gpu.conf").string());
}

TEST_CASE("every gpu setting value is accepted") {
    const auto path = std::filesystem::temp_directory_path() /
                      ("laptop-powerctl-gpu-keys-" + std::to_string(::getpid()) + ".conf");
    const auto load = [&path](const std::string& text) {
        std::ofstream file{path};
        file << text;
        file.close();
        return laptop_powerctl::loadConfig({path});
    };
    for (const std::string value : {"on", "off", "keep"}) {
        const auto config = load("AC_GPU = " + value + "\n");
        REQUIRE(config.has_value());
        REQUIRE(config->invalidKeys.empty());
        REQUIRE(config->acGpu == value);
    }
    for (const std::string value : {"auto", "runtime-pm", "acpi", "none"}) {
        const auto config = load("GPU_OFF_METHOD = " + value + "\n");
        REQUIRE(config.has_value());
        REQUIRE(config->invalidKeys.empty());
        REQUIRE(config->gpuOffMethod == value);
    }
    std::filesystem::remove(path);
}

TEST_CASE("invalid gpu values are reported and keep the defaults") {
    const auto config = laptop_powerctl::loadConfig({FIXTURES / "gpu_invalid.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->invalidKeys.size() == 2);
    REQUIRE(config->invalidKeys.at(0) == "AC_GPU");
    REQUIRE(config->invalidKeys.at(1) == "GPU_OFF_METHOD");
    REQUIRE(config->acGpu == "keep");
    REQUIRE(config->gpuOffMethod == "auto");
}

TEST_CASE("user layer overrides system layer") {
    const auto config =
        laptop_powerctl::loadConfig({FIXTURES / "system.conf", FIXTURES / "user.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->batteryProfile == "power-saver");
    REQUIRE(config->acProfile == "balanced");
    REQUIRE(config->pollIntervalMs == 1500);
    REQUIRE(config->origins.at("POLL_INTERVAL_MS") == (FIXTURES / "user.conf").string());
    REQUIRE(config->origins.at("AC_PROFILE") == (FIXTURES / "system.conf").string());
}

TEST_CASE("poll interval is clamped") {
    const auto config = laptop_powerctl::loadConfig({FIXTURES / "powerctl_zero.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->pollIntervalMs == 200);
    REQUIRE(config->origins.at("POLL_INTERVAL_MS") == "clamped");
}

TEST_CASE("partial configuration keeps the other defaults") {
    const auto config = laptop_powerctl::loadConfig({FIXTURES / "powerctl_partial.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->batteryProfile == "power-saver");
    REQUIRE(config->acProfile == "balanced");
    REQUIRE(config->unknownKeys.empty());
}

TEST_CASE("removed hook command keys are unknown") {
    const auto config = laptop_powerctl::loadConfig({FIXTURES / "hooks.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->unknownKeys.size() == 2);
    REQUIRE(config->unknownKeys.at(0) == "HOOK_ON_AC");
    REQUIRE(config->unknownKeys.at(1) == "HOOK_ON_BATTERY");
    REQUIRE(config->hookTimeout == 5);
    REQUIRE(config->origins.at("HOOK_TIMEOUT") == (FIXTURES / "hooks.conf").string());
}

TEST_CASE("hook timeout is clamped") {
    const auto low = laptop_powerctl::loadConfig({FIXTURES / "hooks_zero.conf"});
    REQUIRE(low.has_value());
    REQUIRE(low->hookTimeout == 1);
    REQUIRE(low->origins.at("HOOK_TIMEOUT") == "clamped");

    const auto high = laptop_powerctl::loadConfig({FIXTURES / "hooks_high.conf"});
    REQUIRE(high.has_value());
    REQUIRE(high->hookTimeout == 600);
    REQUIRE(high->origins.at("HOOK_TIMEOUT") == "clamped");
}

TEST_CASE("the system config path follows the configured sysconfdir") {
    unsetenv("LAPTOP_POWERCTL_SYSTEM_CONFIG");
    const auto path = laptop_powerctl::systemConfigPath();
    REQUIRE(path.filename() == "laptop-powerctl.conf");
    setenv("LAPTOP_POWERCTL_SYSTEM_CONFIG", "/tmp/custom.conf", 1);
    REQUIRE(laptop_powerctl::systemConfigPath() == "/tmp/custom.conf");
    unsetenv("LAPTOP_POWERCTL_SYSTEM_CONFIG");
}

TEST_CASE("a hash inside a value is not a comment") {
    const auto path = std::filesystem::temp_directory_path() /
                      ("laptop-powerctl-hash-" + std::to_string(::getpid()) + ".conf");
    {
        std::ofstream file{path};
        file << "AC_PROFILE = balanced # kept in the value\n";
    }
    const auto config = laptop_powerctl::loadConfig({path});
    std::filesystem::remove(path);
    REQUIRE(config.has_value());
    REQUIRE(config->invalidKeys.size() == 1);
    REQUIRE(config->invalidKeys.at(0) == "AC_PROFILE");
    REQUIRE(config->acProfile == "balanced");
}

TEST_CASE("removed display keys are unknown") {
    const auto config = laptop_powerctl::loadConfig({FIXTURES / "bad.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->unknownKeys.size() == 2);
    REQUIRE(config->unknownKeys.at(0) == "AC_VRR");
    REQUIRE(config->unknownKeys.at(1) == "OUTPUT_NAME");
}

TEST_CASE("invalid values are reported and keep the default") {
    const auto config = laptop_powerctl::loadConfig({FIXTURES / "bad_value.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->hookTimeout == 10);
    REQUIRE(config->pollIntervalMs == 2000);
    REQUIRE(config->invalidKeys.size() == 2);
}

TEST_CASE("invalid profile values are reported") {
    const auto config = laptop_powerctl::loadConfig({FIXTURES / "profile_invalid.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->invalidKeys.size() == 2);
    REQUIRE(config->invalidKeys.at(0) == "AC_PROFILE");
    REQUIRE(config->invalidKeys.at(1) == "BATTERY_PROFILE");
    REQUIRE(config->acProfile == "balanced");
    REQUIRE(config->batteryProfile == "power-saver");
}

TEST_CASE("booleans accept words") {
    const auto config = laptop_powerctl::loadConfig({FIXTURES / "booleans.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->wifiPowerSave);
    REQUIRE(config->usbAutosuspend);
}

TEST_CASE("brightness keys are parsed") {
    const auto path = std::filesystem::temp_directory_path() /
                      ("laptop-powerctl-brightness-keys-" + std::to_string(::getpid()) + ".conf");
    {
        std::ofstream file{path};
        file << "AC_BRIGHTNESS = 40\n"
                "BATTERY_BRIGHTNESS = 100\n"
                "BACKLIGHT = intel_backlight\n";
    }
    const auto config = laptop_powerctl::loadConfig({path});
    std::filesystem::remove(path);
    REQUIRE(config.has_value());
    REQUIRE(config->invalidKeys.empty());
    REQUIRE(config->acBrightness == "40");
    REQUIRE(config->batteryBrightness == "100");
    REQUIRE(config->backlight == "intel_backlight");
    REQUIRE(config->origins.at("AC_BRIGHTNESS") == path.string());
    REQUIRE(config->origins.at("BACKLIGHT") == path.string());
}

TEST_CASE("brightness keep is the default and an accepted value") {
    const auto defaults = laptop_powerctl::loadConfig({});
    REQUIRE(defaults.has_value());
    REQUIRE(defaults->acBrightness == "keep");
    REQUIRE(defaults->batteryBrightness == "keep");
    REQUIRE(defaults->backlight.empty());

    const auto path = std::filesystem::temp_directory_path() /
                      ("laptop-powerctl-brightness-keep-" + std::to_string(::getpid()) + ".conf");
    {
        std::ofstream file{path};
        file << "AC_BRIGHTNESS = keep\nBATTERY_BRIGHTNESS = keep\n";
    }
    const auto config = laptop_powerctl::loadConfig({path});
    std::filesystem::remove(path);
    REQUIRE(config.has_value());
    REQUIRE(config->invalidKeys.empty());
    REQUIRE(config->acBrightness == "keep");
    REQUIRE(config->batteryBrightness == "keep");
}

TEST_CASE("invalid brightness values are reported and keep the defaults") {
    const auto path =
        std::filesystem::temp_directory_path() /
        ("laptop-powerctl-brightness-invalid-" + std::to_string(::getpid()) + ".conf");
    {
        std::ofstream file{path};
        file << "AC_BRIGHTNESS = 0\n"
                "BATTERY_BRIGHTNESS = 101\n";
    }
    const auto config = laptop_powerctl::loadConfig({path});
    std::filesystem::remove(path);
    REQUIRE(config.has_value());
    REQUIRE(config->invalidKeys.size() == 2);
    REQUIRE(config->invalidKeys.at(0) == "AC_BRIGHTNESS");
    REQUIRE(config->invalidKeys.at(1) == "BATTERY_BRIGHTNESS");
    REQUIRE(config->acBrightness == "keep");
    REQUIRE(config->batteryBrightness == "keep");
}

TEST_CASE("a non-numeric brightness value is invalid") {
    const auto path = std::filesystem::temp_directory_path() /
                      ("laptop-powerctl-brightness-word-" + std::to_string(::getpid()) + ".conf");
    {
        std::ofstream file{path};
        file << "AC_BRIGHTNESS = half\n";
    }
    const auto config = laptop_powerctl::loadConfig({path});
    std::filesystem::remove(path);
    REQUIRE(config.has_value());
    REQUIRE(config->invalidKeys.size() == 1);
    REQUIRE(config->acBrightness == "keep");
}

TEST_CASE("an invalid backlight name is reported") {
    const auto path = std::filesystem::temp_directory_path() /
                      ("laptop-powerctl-backlight-name-" + std::to_string(::getpid()) + ".conf");
    {
        std::ofstream file{path};
        file << "BACKLIGHT = ../x\n";
    }
    const auto config = laptop_powerctl::loadConfig({path});
    std::filesystem::remove(path);
    REQUIRE(config.has_value());
    REQUIRE(config->invalidKeys.size() == 1);
    REQUIRE(config->invalidKeys.at(0) == "BACKLIGHT");
    REQUIRE(config->backlight.empty());

    const auto empty = laptop_powerctl::loadConfig({});
    REQUIRE(empty.has_value());
    REQUIRE(empty->invalidKeys.empty());
    REQUIRE(empty->backlight.empty());
}

TEST_CASE("the charge limit is parsed") {
    const auto path = std::filesystem::temp_directory_path() /
                      ("laptop-powerctl-charge-limit-" + std::to_string(::getpid()) + ".conf");
    {
        std::ofstream file{path};
        file << "CHARGE_LIMIT = 80\n";
    }
    const auto config = laptop_powerctl::loadConfig({path});
    REQUIRE(config.has_value());
    REQUIRE(config->invalidKeys.empty());
    REQUIRE(config->chargeLimit == "80");
    REQUIRE(config->origins.at("CHARGE_LIMIT") == path.string());

    {
        std::ofstream file{path};
        file << "CHARGE_LIMIT = keep\n";
    }
    const auto keep = laptop_powerctl::loadConfig({path});
    std::filesystem::remove(path);
    REQUIRE(keep.has_value());
    REQUIRE(keep->invalidKeys.empty());
    REQUIRE(keep->chargeLimit == "keep");
}

TEST_CASE("invalid charge limits are reported and keep the default") {
    const auto path = std::filesystem::temp_directory_path() /
                      ("laptop-powerctl-charge-invalid-" + std::to_string(::getpid()) + ".conf");
    const auto load = [&path](const std::string& text) {
        std::ofstream file{path};
        file << "CHARGE_LIMIT = " + text + "\n";
        file.close();
        return laptop_powerctl::loadConfig({path});
    };
    for (const std::string value : {"0", "101", "word", ""}) {
        const auto config = load(value);
        REQUIRE(config.has_value());
        REQUIRE(config->invalidKeys.size() == 1);
        REQUIRE(config->invalidKeys.at(0) == "CHARGE_LIMIT");
        REQUIRE(config->chargeLimit == "keep");
    }
    std::filesystem::remove(path);
}

TEST_CASE("the conservation mode is parsed") {
    const auto path = std::filesystem::temp_directory_path() /
                      ("laptop-powerctl-conservation-" + std::to_string(::getpid()) + ".conf");
    const auto load = [&path](const std::string& text) {
        std::ofstream file{path};
        file << "CONSERVATION_MODE = " + text + "\n";
        file.close();
        return laptop_powerctl::loadConfig({path});
    };
    const auto defaults = laptop_powerctl::loadConfig({});
    REQUIRE(defaults.has_value());
    REQUIRE(defaults->conservationMode == "auto");
    for (const std::string value : {"auto", "on", "off"}) {
        const auto config = load(value);
        REQUIRE(config.has_value());
        REQUIRE(config->invalidKeys.empty());
        REQUIRE(config->conservationMode == value);
        REQUIRE(config->origins.at("CONSERVATION_MODE") == path.string());
    }
    std::filesystem::remove(path);
}

TEST_CASE("invalid conservation modes are reported and keep the default") {
    const auto path = std::filesystem::temp_directory_path() /
                      ("laptop-powerctl-conservation-bad-" + std::to_string(::getpid()) + ".conf");
    for (const std::string value : {"1", "true", "keep", ""}) {
        {
            std::ofstream file{path};
            file << "CONSERVATION_MODE = " + value + "\n";
        }
        const auto config = laptop_powerctl::loadConfig({path});
        REQUIRE(config.has_value());
        REQUIRE(config->invalidKeys.size() == 1);
        REQUIRE(config->invalidKeys.at(0) == "CONSERVATION_MODE");
        REQUIRE(config->conservationMode == "auto");
    }
    std::filesystem::remove(path);
}

TEST_CASE("sample configuration is valid") {
    const auto config = laptop_powerctl::loadConfig({"etc/laptop-powerctl.conf"});
    REQUIRE(config.has_value());
    REQUIRE(config->unknownKeys.empty());
    REQUIRE(config->invalidKeys.empty());
    REQUIRE(config->batteryProfile == "power-saver");
    REQUIRE(config->trickleCharge == "auto");
    REQUIRE(config->hookTimeout == 10);
    REQUIRE(config->acGpu == "keep");
    REQUIRE(config->batteryGpu == "keep");
    REQUIRE(config->gpuOffMethod == "auto");
    REQUIRE(config->acBrightness == "keep");
    REQUIRE(config->batteryBrightness == "keep");
    REQUIRE(config->backlight.empty());
    REQUIRE(config->chargeLimit == "keep");
    REQUIRE(config->conservationMode == "auto");
}

TEST_CASE("malformed config lines are invalid") {
    const auto path = std::filesystem::temp_directory_path() /
                      ("laptop-powerctl-malformed-" + std::to_string(::getpid()) + ".conf");
    const auto load = [&path](const std::string& text) {
        std::ofstream file{path};
        file << text;
        file.close();
        return laptop_powerctl::loadConfig({path});
    };
    {
        const auto config = load("AC_GPU off\n");
        REQUIRE(config.has_value());
        REQUIRE(config->invalidKeys == std::vector<std::string>{"AC_GPU off"});
        REQUIRE(config->acGpu == "keep");
    }
    {
        const auto config = load("  = off  \n");
        REQUIRE(config.has_value());
        REQUIRE(config->invalidKeys == std::vector<std::string>{"= off"});
    }
    {
        const auto config = load("\n# AC_GPU off\n");
        REQUIRE(config.has_value());
        REQUIRE(config->invalidKeys.empty());
        REQUIRE(config->unknownKeys.empty());
    }
    std::filesystem::remove(path);
}
