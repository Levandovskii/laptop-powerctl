#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <optional>
#include <string>

#include "powerctl/paths.hpp"
#include "powerctl/pm.hpp"
#include "powerctl/sysfs.hpp"

namespace {

const powerctl::Config& defaults() {
    static const auto config = powerctl::loadConfig({}).value();
    return config;
}

}

TEST_CASE("pm values per source") {
    using powerctl::PowerSource;
    REQUIRE(powerctl::pmValueFor("audio_power_save", defaults(), PowerSource::Ac) == "0");
    REQUIRE(powerctl::pmValueFor("audio_power_save", defaults(), PowerSource::Battery) == "1");
    REQUIRE_FALSE(powerctl::pmValueFor("wifi_power_save", defaults(), PowerSource::Battery));
    REQUIRE(powerctl::pmValueFor("usb_charging", defaults(), PowerSource::Battery) == "0");
    REQUIRE(powerctl::pmValueFor("usb_charging", defaults(), PowerSource::Ac) == "1");
    REQUIRE_FALSE(powerctl::pmValueFor("usb_autosuspend", defaults(), PowerSource::Battery));
    REQUIRE_FALSE(powerctl::pmValueFor("unknown", defaults(), PowerSource::Ac));
}

TEST_CASE("pm values honour config flags") {
    auto config = defaults();
    config.wifiPowerSave = true;
    config.usbAutosuspend = true;
    REQUIRE(powerctl::pmValueFor("wifi_power_save", config, powerctl::PowerSource::Battery) == "Y");
    REQUIRE(powerctl::pmValueFor("wifi_power_save", config, powerctl::PowerSource::Ac) == "N");
    REQUIRE(powerctl::pmValueFor("usb_autosuspend", config, powerctl::PowerSource::Battery) ==
            "auto");
    REQUIRE(powerctl::pmValueFor("usb_autosuspend", config, powerctl::PowerSource::Ac) == "on");
}

TEST_CASE("pm value validation") {
    REQUIRE(powerctl::pmValueAllowed("audio_power_save", "1"));
    REQUIRE_FALSE(powerctl::pmValueAllowed("audio_power_save", "10"));
    REQUIRE_FALSE(powerctl::pmValueAllowed("audio_power_save", "abc"));
    REQUIRE(powerctl::pmValueAllowed("wifi_power_save", "Y"));
    REQUIRE_FALSE(powerctl::pmValueAllowed("wifi_power_save", "y"));
    REQUIRE(powerctl::pmValueAllowed("usb_charging", "0"));
    REQUIRE_FALSE(powerctl::pmValueAllowed("usb_charging", "2"));
    REQUIRE(powerctl::pmValueAllowed("usb_autosuspend", "auto"));
    REQUIRE_FALSE(powerctl::pmValueAllowed("usb_autosuspend", "off"));
    REQUIRE_FALSE(powerctl::pmValueAllowed("unknown", "1"));
}

TEST_CASE("pm knobs table") {
    const auto knobs = powerctl::pmKnobs();
    REQUIRE(knobs.size() == 3);
    REQUIRE(knobs[0].key == "audio_power_save");
    REQUIRE(knobs[1].key == "wifi_power_save");
    REQUIRE(knobs[2].key == "usb_charging");
}

TEST_CASE("knob availability follows sysfs") {
    REQUIRE(powerctl::pmKnobAvailable("tests/fixtures/sys_pm", "audio_power_save"));
    REQUIRE_FALSE(powerctl::pmKnobAvailable("tests/fixtures/sys_pm", "usb_charging"));
    REQUIRE_FALSE(powerctl::pmKnobAvailable("tests/fixtures/sys_pm", "unknown"));
}

TEST_CASE("helper executable honours the override") {
    setenv("POWERCTL_HELPER", "/tmp/custom-helper", 1);
    REQUIRE(powerctl::helperExecutable() == "/tmp/custom-helper");
    unsetenv("POWERCTL_HELPER");
    REQUIRE(powerctl::helperExecutable() == "/usr/local/bin/powerctl-helper");
}

TEST_CASE("helper profile set validates the name") {
    REQUIRE_FALSE(powerctl::helperProfileSet("turbo").has_value());
    REQUIRE(powerctl::helperProfileSet("turbo").error() == powerctl::Error::Invalid);
}

TEST_CASE("helper pm set rejects bad values") {
    const auto result = powerctl::helperPmSet("tests/fixtures/sys_pm", "audio_power_save", "9x");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == powerctl::Error::Invalid);
}

TEST_CASE("helper pm set writes an existing knob") {
    REQUIRE(powerctl::helperPmSet("tests/fixtures/sys_pm", "audio_power_save", "1").has_value());
    const auto value = powerctl::readSysfs("tests/fixtures/sys_pm",
                                           "module/snd_hda_intel/parameters/power_save");
    REQUIRE(value.has_value());
    REQUIRE(*value == "1");
}
