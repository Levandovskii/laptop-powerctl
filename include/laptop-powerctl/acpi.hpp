#pragma once

#include <expected>
#include <string_view>

#include "laptop-powerctl/error.hpp"
#include "laptop-powerctl/gpu.hpp"

namespace laptop_powerctl {

bool acpiCallAvailable(const GpuPaths& paths);
std::expected<void, Error> acpiCallEnsure(const GpuPaths& paths);
bool acpiPathValid(std::string_view path);
std::expected<void, Error>
acpiCall(const GpuPaths& paths, std::string_view path, std::string_view method);

}
