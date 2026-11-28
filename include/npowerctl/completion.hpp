#pragma once

#include <expected>
#include <string_view>

#include "npowerctl/error.hpp"

namespace npowerctl {

std::expected<std::string, Error> completion(std::string_view shell);

}
