#pragma once

#include <expected>
#include <string_view>

#include "powerctl/error.hpp"

namespace powerctl {

std::expected<void, Error> notifySend(std::string_view summary, std::string_view body);

}
