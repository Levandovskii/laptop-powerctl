#pragma once

#include <cstdlib>
#include <filesystem>
#include <string_view>

namespace niri_powerctl {

inline std::filesystem::path helperExecutable() {
    if (const char* override = std::getenv("NIRI_POWERCTL_HELPER");
        override != nullptr && *override != '\0')
        return override;
    return "/usr/local/bin/niri-powerctl-helper";
}

}
