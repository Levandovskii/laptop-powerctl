#pragma once

#include <expected>
#include <string_view>

#include "niri-powerctl/error.hpp"

namespace niri_powerctl {

std::expected<void, Error> notifySend(std::string_view summary, std::string_view body);

}
