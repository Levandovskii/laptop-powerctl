#pragma once

#include <expected>
#include <string_view>

#include "niri-powerctl/error.hpp"

namespace niri_powerctl {

std::expected<std::string, Error> completion(std::string_view shell);

}
