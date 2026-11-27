#include "powerctl/session.hpp"

#include <cstdlib>
#include <fstream>
#include <string>

namespace powerctl {

std::string sessionContent(bool eco) {
    if (!eco)
        return {};
    return "debug {\n"
           "    ignore-drm-device \"/dev/dri/card1\"\n"
           "    ignore-drm-device \"/dev/dri/renderD129\"\n"
           "}\n";
}

std::expected<void, Error> sessionWrite(const std::filesystem::path& include, bool eco) {
    std::ofstream file{include, std::ios::trunc};
    if (!file)
        return std::unexpected(Error::Io);
    const std::string content = sessionContent(eco);
    file.write(content.data(), static_cast<std::streamsize>(content.size()));
    file.flush();
    if (!file)
        return std::unexpected(Error::Io);
    return {};
}

bool sessionIsEco(const std::filesystem::path& include) {
    std::ifstream file{include};
    if (!file)
        return false;
    std::string line;
    while (std::getline(file, line)) {
        if (line.find("ignore-drm-device") != std::string::npos)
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
