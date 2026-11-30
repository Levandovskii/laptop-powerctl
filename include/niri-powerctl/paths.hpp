#pragma once

#include <cstdlib>
#include <filesystem>
#include <string_view>

namespace niri_powerctl {

inline std::filesystem::path helperExecutable() {
    if (const char* override = std::getenv("NIRI_POWERCTL_HELPER");
        override != nullptr && *override != '\0')
        return override;
    std::error_code error;
    const auto self = std::filesystem::read_symlink("/proc/self/exe", error);
    if (!error)
        return self.parent_path() / "niri-powerctl-helper";
    return "niri-powerctl-helper";
}

}
