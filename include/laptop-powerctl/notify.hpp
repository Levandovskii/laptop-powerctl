#pragma once

#include <expected>
#include <string_view>
#include <sys/types.h>

#include "laptop-powerctl/error.hpp"

namespace laptop_powerctl {

bool notifyAvailable(uid_t uid, const char* busAddress);
std::expected<void, Error> notifySend(std::string_view summary, std::string_view body);

}
