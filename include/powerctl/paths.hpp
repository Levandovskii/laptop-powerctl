#pragma once

#include <cstdlib>
#include <filesystem>
#include <string_view>

namespace powerctl {

inline std::filesystem::path helperExecutable() {
    if (const char* override = std::getenv("POWERCTL_HELPER");
        override != nullptr && *override != '\0')
        return override;
    return "/usr/local/bin/powerctl-helper";
}

} // namespace powerctl
