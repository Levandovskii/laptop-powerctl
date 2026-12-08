#pragma once

#include <expected>
#include <string_view>

#include "laptop-powerctl/error.hpp"

namespace laptop_powerctl {

std::expected<std::string, Error> completion(std::string_view shell);

}
