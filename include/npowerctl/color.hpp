#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

#include "npowerctl/error.hpp"

namespace npowerctl {

enum class ColorMode : std::uint8_t { Auto, Always, Never };

constexpr std::string_view COLOR_RED{"31"};
constexpr std::string_view COLOR_GREEN{"32"};
constexpr std::string_view COLOR_YELLOW{"33"};
constexpr std::string_view COLOR_BLUE{"34"};
constexpr std::string_view COLOR_CYAN{"36"};
constexpr std::string_view COLOR_DIM{"2"};

std::expected<ColorMode, Error> parseColorMode(std::string_view text);
void initColor(ColorMode mode, bool stdoutIsTerminal, bool stderrIsTerminal);
bool stdoutColorEnabled();
bool stderrColorEnabled();
bool unicodeEnabled();
std::string paintOut(std::string_view text, std::string_view code);
std::string paintErr(std::string_view text, std::string_view code);
std::string_view markerOn();
std::string_view markerOff();
} // namespace npowerctl
