#include "niri-powerctl/session.hpp"

#include <cstdlib>
#include <fstream>
#include <string>

namespace niri_powerctl {

std::string sessionContent(bool eco, std::span<const std::string> nodes) {
    if (!eco)
        return {};
    std::string text{"// managed by niri-powerctl: eco\ndebug {\n"};
    for (const auto& node : nodes) {
        text += "    ignore-drm-device \"";
        text += node;
        text += "\"\n";
    }
    text += "}\n";
    return text;
}

std::expected<void, Error>
sessionWrite(const std::filesystem::path& include, bool eco, std::span<const std::string> nodes) {
    std::ofstream file{include, std::ios::trunc};
    if (!file.is_open())
        return std::unexpected(Error::Io);
    const std::string content = sessionContent(eco, nodes);
    file.write(content.data(), static_cast<std::streamsize>(content.size()));
    file.flush();
    if (!file)
        return std::unexpected(Error::Io);
    return {};
}

bool sessionIsEco(const std::filesystem::path& include) {
    std::ifstream file{include};
    if (!file.is_open())
        return false;
    std::string line;
    while (std::getline(file, line)) {
        if (line.contains("managed by niri-powerctl: eco") || line.contains("ignore-drm-device"))
            return true;
    }
    return false;
}

std::filesystem::path sessionIncludePath() {
    if (const char* configHome = std::getenv("XDG_CONFIG_HOME");
        configHome != nullptr && *configHome != '\0')
        return std::filesystem::path{configHome} / "niri" / "power-mode.kdl";
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0')
        return std::filesystem::path{home} / ".config" / "niri" / "power-mode.kdl";
    return {};
}

}
