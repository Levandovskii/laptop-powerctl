#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <optional>
#include <string>

#include "npowerctl/paths.hpp"
#include "npowerctl/pm.hpp"
#include "npowerctl/sysfs.hpp"

namespace {

const npowerctl::Config& defaults() {
    static const auto config = npowerctl::loadConfig({}).value();
    return config;
}

}

TEST_CASE("pm values per source") {
    using npowerctl::PowerSource;
    REQUIRE(npowerctl::pmValueFor("audio_power_save", defaults(), PowerSource::Ac) == "0");
    REQUIRE(npowerctl::pmValueFor("audio_power_save", defaults(), PowerSource::Battery) == "1");
    REQUIRE_FALSE(npowerctl::pmValueFor("wifi_power_save", defaults(), PowerSource::Battery));
    REQUIRE(npowerctl::pmValueFor("usb_charging", defaults(), PowerSource::Battery) == "0");
    REQUIRE(npowerctl::pmValueFor("usb_charging", defaults(), PowerSource::Ac) == "1");
    REQUIRE_FALSE(npowerctl::pmValueFor("usb_autosuspend", defaults(), PowerSource::Battery));
    REQUIRE_FALSE(npowerctl::pmValueFor("unknown", defaults(), PowerSource::Ac));
}

TEST_CASE("pm values honour config flags") {
    auto config = defaults();
    config.wifiPowerSave = true;
    config.usbAutosuspend = true;
    REQUIRE(npowerctl::pmValueFor("wifi_power_save", config, npowerctl::PowerSource::Battery) == "Y");
    REQUIRE(npowerctl::pmValueFor("wifi_power_save", config, npowerctl::PowerSource::Ac) == "N");
    REQUIRE(npowerctl::pmValueFor("usb_autosuspend", config, npowerctl::PowerSource::Battery) ==
            "auto");
    REQUIRE(npowerctl::pmValueFor("usb_autosuspend", config, npowerctl::PowerSource::Ac) == "on");
}

TEST_CASE("pm value validation") {
    REQUIRE(npowerctl::pmValueAllowed("audio_power_save", "1"));
    REQUIRE_FALSE(npowerctl::pmValueAllowed("audio_power_save", "10"));
    REQUIRE_FALSE(npowerctl::pmValueAllowed("audio_power_save", "abc"));
    REQUIRE(npowerctl::pmValueAllowed("wifi_power_save", "Y"));
    REQUIRE_FALSE(npowerctl::pmValueAllowed("wifi_power_save", "y"));
    REQUIRE(npowerctl::pmValueAllowed("usb_charging", "0"));
    REQUIRE_FALSE(npowerctl::pmValueAllowed("usb_charging", "2"));
    REQUIRE(npowerctl::pmValueAllowed("usb_autosuspend", "auto"));
    REQUIRE_FALSE(npowerctl::pmValueAllowed("usb_autosuspend", "off"));
    REQUIRE_FALSE(npowerctl::pmValueAllowed("unknown", "1"));
}

TEST_CASE("pm knobs table") {
    const auto knobs = npowerctl::pmKnobs();
    REQUIRE(knobs.size() == 3);
    REQUIRE(knobs[0].key == "audio_power_save");
    REQUIRE(knobs[1].key == "wifi_power_save");
    REQUIRE(knobs[2].key == "usb_charging");
}

TEST_CASE("knob availability follows sysfs") {
    REQUIRE(npowerctl::pmKnobAvailable("tests/fixtures/sys_pm", "audio_power_save"));
    REQUIRE_FALSE(npowerctl::pmKnobAvailable("tests/fixtures/sys_pm", "usb_charging"));
    REQUIRE_FALSE(npowerctl::pmKnobAvailable("tests/fixtures/sys_pm", "unknown"));
}

TEST_CASE("helper executable honours the override") {
    setenv("NPOWERCTL_HELPER", "/tmp/custom-helper", 1);
    REQUIRE(npowerctl::helperExecutable() == "/tmp/custom-helper");
    unsetenv("NPOWERCTL_HELPER");
    REQUIRE(npowerctl::helperExecutable() == "/usr/local/bin/niri-powerctl-helper");
}

TEST_CASE("helper profile set validates the name") {
    REQUIRE_FALSE(npowerctl::helperProfileSet("turbo").has_value());
    REQUIRE(npowerctl::helperProfileSet("turbo").error() == npowerctl::Error::Invalid);
}

TEST_CASE("helper pm set rejects bad values") {
    const auto result = npowerctl::helperPmSet("tests/fixtures/sys_pm", "audio_power_save", "9x");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == npowerctl::Error::Invalid);
}

TEST_CASE("helper pm set writes an existing knob") {
    REQUIRE(npowerctl::helperPmSet("tests/fixtures/sys_pm", "audio_power_save", "1").has_value());
    const auto value = npowerctl::readSysfs("tests/fixtures/sys_pm",
                                           "module/snd_hda_intel/parameters/power_save");
    REQUIRE(value.has_value());
    REQUIRE(*value == "1");
}
