#include "npowerctl/color.hpp"

#include <cstdlib>
#include <string>

namespace npowerctl {
namespace {

bool gStdoutColor{false};
bool gStderrColor{false};
bool gUnicode{true};

bool enabledFor(ColorMode mode, bool isTerminal) {
    if (mode == ColorMode::Always)
        return true;
    if (mode == ColorMode::Never)
        return false;
    if (!isTerminal)
        return false;
    if (const char* noColor = std::getenv("NO_COLOR"); noColor != nullptr && *noColor != '\0')
        return false;
    if (const char* term = std::getenv("TERM"); term != nullptr && std::string_view{term} == "dumb")
        return false;
    return true;
}

std::string wrap(std::string_view text, std::string_view code, bool enabled) {
    if (!enabled)
        return std::string{text};
    return std::string{"\x1b["} + std::string{code} + "m" + std::string{text} + "\x1b[0m";
}

} // namespace

std::expected<ColorMode, Error> parseColorMode(std::string_view text) {
    if (text == "auto")
        return ColorMode::Auto;
    if (text == "always")
        return ColorMode::Always;
    if (text == "never")
        return ColorMode::Never;
    return std::unexpected(Error::Invalid);
}

void initColor(ColorMode mode, bool stdoutIsTerminal, bool stderrIsTerminal) {
    gStdoutColor = enabledFor(mode, stdoutIsTerminal);
    gStderrColor = enabledFor(mode, stderrIsTerminal);
    const char* term = std::getenv("TERM");
    gUnicode = term == nullptr || std::string_view{term} != "dumb";
}

bool stdoutColorEnabled() {
    return gStdoutColor;
}

bool stderrColorEnabled() {
    return gStderrColor;
}

bool unicodeEnabled() {
    return gUnicode;
}

std::string paintOut(std::string_view text, std::string_view code) {
    return wrap(text, code, gStdoutColor);
}

std::string paintErr(std::string_view text, std::string_view code) {
    return wrap(text, code, gStderrColor);
}

std::string_view markerOn() {
    return gUnicode ? "\u25cf" : "*";
}

std::string_view markerOff() {
    return gUnicode ? "\u25cb" : "o";
}
} // namespace npowerctl
