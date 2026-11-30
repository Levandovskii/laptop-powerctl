#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <optional>
#include <string>

#include "niri-powerctl/paths.hpp"
#include "niri-powerctl/pm.hpp"
#include "niri-powerctl/sysfs.hpp"

namespace {

const niri_powerctl::Config& defaults() {
    static const auto config = niri_powerctl::loadConfig({}).value();
    return config;
}

}

TEST_CASE("pm values per source") {
    using niri_powerctl::PowerSource;
    REQUIRE(niri_powerctl::pmValueFor("audio_power_save", defaults(), PowerSource::Ac) == "0");
    REQUIRE(niri_powerctl::pmValueFor("audio_power_save", defaults(), PowerSource::Battery) == "1");
    REQUIRE_FALSE(niri_powerctl::pmValueFor("wifi_power_save", defaults(), PowerSource::Battery));
    REQUIRE(niri_powerctl::pmValueFor("usb_charging", defaults(), PowerSource::Battery) == "0");
    REQUIRE(niri_powerctl::pmValueFor("usb_charging", defaults(), PowerSource::Ac) == "1");
    REQUIRE_FALSE(niri_powerctl::pmValueFor("usb_autosuspend", defaults(), PowerSource::Battery));
    REQUIRE_FALSE(niri_powerctl::pmValueFor("unknown", defaults(), PowerSource::Ac));
}

TEST_CASE("pm values honour config flags") {
    auto config = defaults();
    config.wifiPowerSave = true;
    config.usbAutosuspend = true;
    REQUIRE(niri_powerctl::pmValueFor(
                "wifi_power_save", config, niri_powerctl::PowerSource::Battery) == "Y");
    REQUIRE(niri_powerctl::pmValueFor("wifi_power_save", config, niri_powerctl::PowerSource::Ac) ==
            "N");
    REQUIRE(niri_powerctl::pmValueFor(
                "usb_autosuspend", config, niri_powerctl::PowerSource::Battery) == "auto");
    REQUIRE(niri_powerctl::pmValueFor("usb_autosuspend", config, niri_powerctl::PowerSource::Ac) ==
            "on");
}

TEST_CASE("pm value validation") {
    REQUIRE(niri_powerctl::pmValueAllowed("audio_power_save", "1"));
    REQUIRE_FALSE(niri_powerctl::pmValueAllowed("audio_power_save", "10"));
    REQUIRE_FALSE(niri_powerctl::pmValueAllowed("audio_power_save", "abc"));
    REQUIRE(niri_powerctl::pmValueAllowed("wifi_power_save", "Y"));
    REQUIRE_FALSE(niri_powerctl::pmValueAllowed("wifi_power_save", "y"));
    REQUIRE(niri_powerctl::pmValueAllowed("usb_charging", "0"));
    REQUIRE_FALSE(niri_powerctl::pmValueAllowed("usb_charging", "2"));
    REQUIRE(niri_powerctl::pmValueAllowed("usb_autosuspend", "auto"));
    REQUIRE_FALSE(niri_powerctl::pmValueAllowed("usb_autosuspend", "off"));
    REQUIRE_FALSE(niri_powerctl::pmValueAllowed("unknown", "1"));
}

TEST_CASE("pm knobs table") {
    const auto knobs = niri_powerctl::pmKnobs();
    REQUIRE(knobs.size() == 3);
    REQUIRE(knobs[0].key == "audio_power_save");
    REQUIRE(knobs[1].key == "wifi_power_save");
    REQUIRE(knobs[2].key == "usb_charging");
}

TEST_CASE("knob availability follows sysfs") {
    REQUIRE(niri_powerctl::pmKnobAvailable("tests/fixtures/sys_pm", "audio_power_save"));
    REQUIRE_FALSE(niri_powerctl::pmKnobAvailable("tests/fixtures/sys_pm", "usb_charging"));
    REQUIRE_FALSE(niri_powerctl::pmKnobAvailable("tests/fixtures/sys_pm", "unknown"));
}

TEST_CASE("helper executable honours the override") {
    setenv("NIRI_POWERCTL_HELPER", "/tmp/custom-helper", 1);
    REQUIRE(niri_powerctl::helperExecutable() == "/tmp/custom-helper");
    unsetenv("NIRI_POWERCTL_HELPER");
    const auto helper = niri_powerctl::helperExecutable();
    REQUIRE(helper.filename() == "niri-powerctl-helper");
    REQUIRE_FALSE(helper.parent_path().empty());
}

TEST_CASE("helper profile set validates the name") {
    REQUIRE_FALSE(niri_powerctl::helperProfileSet("turbo").has_value());
    REQUIRE(niri_powerctl::helperProfileSet("turbo").error() == niri_powerctl::Error::Invalid);
}

TEST_CASE("helper pm set rejects bad values") {
    const auto result =
        niri_powerctl::helperPmSet("tests/fixtures/sys_pm", "audio_power_save", "9x");
    REQUIRE_FALSE(result.has_value());
    REQUIRE(result.error() == niri_powerctl::Error::Invalid);
}

TEST_CASE("helper pm set writes an existing knob") {
    REQUIRE(
        niri_powerctl::helperPmSet("tests/fixtures/sys_pm", "audio_power_save", "1").has_value());
    const auto value = niri_powerctl::readSysfs("tests/fixtures/sys_pm",
                                                "module/snd_hda_intel/parameters/power_save");
    REQUIRE(value.has_value());
    REQUIRE(*value == "1");
}
