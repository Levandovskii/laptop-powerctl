#pragma once

#include <cstdlib>
#include <filesystem>
#include <string_view>

namespace npowerctl {

inline std::filesystem::path helperExecutable() {
    if (const char* override = std::getenv("NPOWERCTL_HELPER");
        override != nullptr && *override != '\0')
        return override;
    return "/usr/local/bin/niri-powerctl-helper";
}

} // namespace npowerctl
