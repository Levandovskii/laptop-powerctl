#include "laptop-powerctl/brightness.hpp"

#include <algorithm>
#include <optional>
#include <string>

#include "laptop-powerctl/sysfs.hpp"

namespace laptop_powerctl {
namespace {

constexpr std::string_view BACKLIGHT_DIR{"class/backlight"};

std::optional<BacklightDevice> readDevice(const std::filesystem::path& directory,
                                          const std::string& name) {
    const auto maximum = sysfsReadInt(directory, "max_brightness");
    if (!maximum || *maximum <= 0)
        return std::nullopt;
    const auto current = sysfsReadInt(directory, "brightness");
    if (!current)
        return std::nullopt;
    return BacklightDevice{
        .name = name,
        .path = directory,
        .current = *current,
        .maximum = *maximum,
    };
}

bool bootVgaDevice(const std::filesystem::path& entry) {
    std::error_code error;
    const auto device = std::filesystem::weakly_canonical(entry / "device", error);
    if (error)
        return false;
    const auto boot = readSysfs(device, "boot_vga");
    return boot && *boot == "1";
}

std::filesystem::path brightnessPath(std::string_view name) {
    return std::filesystem::path{BACKLIGHT_DIR} / std::string{name} / "brightness";
}

}

bool backlightNameValid(std::string_view name) {
    return sysfsNameValid(name, "_-");
}

std::expected<BacklightDevice, Error> backlightFind(const std::filesystem::path& sysfsRoot,
                                                    std::string_view override) {
    const auto directory = sysfsRoot / BACKLIGHT_DIR;
    const auto names = sysfsEntryNames(directory);
    if (names.empty()) {
        std::error_code error;
        const std::filesystem::directory_iterator probe{directory, error};
        if (error)
            return std::unexpected(Error::Unsupported);
    }
    if (!override.empty()) {
        if (!backlightNameValid(override))
            return std::unexpected(Error::NotFound);
        if (std::ranges::find(names, override) == names.end())
            return std::unexpected(Error::NotFound);
        const auto device = readDevice(directory / std::string{override}, std::string{override});
        if (!device)
            return std::unexpected(Error::Unsupported);
        return *device;
    }
    for (const auto& name : names) {
        const auto path = directory / name;
        if (!bootVgaDevice(path))
            continue;
        if (auto device = readDevice(path, name))
            return *device;
    }
    for (const auto& name : names) {
        if (auto device = readDevice(directory / name, name))
            return *device;
    }
    return std::unexpected(Error::Unsupported);
}

std::expected<void, Error>
backlightWrite(const std::filesystem::path& sysfsRoot, std::string_view name, int percent) {
    if (!backlightNameValid(name))
        return std::unexpected(Error::Invalid);
    const auto directory = sysfsRoot / BACKLIGHT_DIR / std::string{name};
    const auto maximum = sysfsReadInt(directory, "max_brightness");
    if (!maximum || *maximum <= 0)
        return std::unexpected(Error::NotFound);
    const int clamped = std::clamp(percent, 1, 100);
    const int value = std::max(1, clamped * *maximum / 100);
    return writeSysfs(sysfsRoot, brightnessPath(name).string(), std::to_string(value));
}

std::expected<void, Error> helperBrightnessSet(const std::filesystem::path& sysfsRoot,
                                               std::string_view name,
                                               std::string_view percent) {
    const auto value = parseInt(percent);
    if (!value)
        return std::unexpected(Error::Invalid);
    return backlightWrite(sysfsRoot, name, *value);
}

}
