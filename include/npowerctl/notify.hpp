#pragma once

#include <expected>
#include <string_view>

#include "npowerctl/error.hpp"

namespace npowerctl {

std::expected<void, Error> notifySend(std::string_view summary, std::string_view body);

}
