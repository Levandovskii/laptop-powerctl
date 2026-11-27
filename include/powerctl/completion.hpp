#pragma once

#include <expected>
#include <string_view>

#include "powerctl/error.hpp"

namespace powerctl {

std::expected<std::string, Error> completion(std::string_view shell);

}
