#pragma once

#include <expected>
#include <string_view>

#include "laptop-powerctl/error.hpp"

namespace laptop_powerctl {

std::expected<void, Error> notifySend(std::string_view summary, std::string_view body);

}
