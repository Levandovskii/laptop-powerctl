#include "niri-powerctl/niri.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <string>

#include "niri-powerctl/exec.hpp"

namespace niri_powerctl {
namespace {

std::string_view trimView(std::string_view text) {
    constexpr std::string_view WHITESPACE{" \t\r\n"};
    const auto first = text.find_first_not_of(WHITESPACE);
    if (first == std::string_view::npos)
        return {};
    const auto last = text.find_last_not_of(WHITESPACE);
    return text.substr(first, last - first + 1);
}

std::size_t indentation(std::string_view line) {
    std::size_t count{0};
    while (count < line.size() && line[count] == ' ')
        ++count;
    return count;
}

std::optional<double> parseRefresh(std::string_view line) {
    const auto separator = line.find('@');
    if (separator == std::string_view::npos)
        return std::nullopt;
    auto rest = line.substr(separator + 1);
    while (!rest.empty() && rest.front() == ' ')
        rest.remove_prefix(1);
    const auto space = rest.find(' ');
    if (space != std::string_view::npos)
        rest = rest.substr(0, space);
    double value{};
    const auto [pointer, error] = std::from_chars(rest.data(), rest.data() + rest.size(), value);
    if (error != std::errc{} || pointer != rest.data() + rest.size())
        return std::nullopt;
    return value;
}

std::string normalizeMode(std::string_view line) {
    const auto separator = line.find('@');
    if (separator == std::string_view::npos)
        return {};
    auto left = trimView(line.substr(0, separator));
    auto right = line.substr(separator + 1);
    while (!right.empty() && right.front() == ' ')
        right.remove_prefix(1);
    const auto space = right.find(' ');
    if (space != std::string_view::npos)
        right = right.substr(0, space);
    right = trimView(right);
    if (left.empty() || right.empty())
        return {};
    return std::string{left} + "@" + std::string{right};
}

}

namespace {

std::string_view headerName(std::string_view header) {
    const auto open = header.rfind('(');
    if (open == std::string_view::npos)
        return {};
    const auto close = header.rfind(')');
    if (close == std::string_view::npos || close <= open)
        return {};
    return header.substr(open + 1, close - open - 1);
}

void applyHeader(OutputState& state, std::string_view header) {
    if (const auto name = headerName(header); !name.empty())
        state.name = std::string{name};
}

bool collectMode(std::string_view line, std::size_t modesIndent, OutputState& state) {
    if (line.empty() || indentation(line) <= modesIndent)
        return false;
    const auto entry = trimView(line);
    const auto space = entry.find(' ');
    state.modes.emplace_back(entry.substr(0, space));
    return true;
}

void applyModeLine(OutputState& state, std::string_view line) {
    constexpr std::string_view NEEDLE{"Current mode:"};
    const auto position = line.find(NEEDLE);
    if (position == std::string_view::npos)
        return;
    state.modeLine = std::string{trimView(line.substr(position + NEEDLE.size()))};
    state.mode = normalizeMode(state.modeLine);
    state.refreshHz = parseRefresh(state.modeLine);
}

void applyVrrLine(OutputState& state, std::string_view line) {
    constexpr std::string_view NEEDLE{"Variable refresh rate:"};
    const auto position = line.find(NEEDLE);
    if (position == std::string_view::npos)
        return;
    const auto value = line.substr(position + NEEDLE.size());
    state.vrrSupported = value.contains("supported");
    state.vrrEnabled = value.contains("enabled") && !value.contains("disabled");
}

}

OutputState parseOutputs(std::string_view text, std::string_view outputName) {
    OutputState state;
    std::vector<std::string_view> lines;
    std::size_t start{0};
    while (start <= text.size()) {
        const auto end = text.find('\n', start);
        if (end == std::string_view::npos) {
            lines.push_back(text.substr(start));
            break;
        }
        lines.push_back(text.substr(start, end - start));
        start = end + 1;
    }

    std::size_t headerIndex = lines.size();
    for (std::size_t index = 0; index < lines.size(); ++index) {
        if (!lines[index].starts_with("Output "))
            continue;
        if (outputName.empty() || headerName(lines[index]) == outputName) {
            headerIndex = index;
            break;
        }
    }
    if (headerIndex == lines.size())
        return state;

    applyHeader(state, lines[headerIndex]);

    bool inModes{false};
    std::size_t modesIndent{0};
    for (std::size_t index = headerIndex + 1; index < lines.size(); ++index) {
        const auto line = lines[index];
        if (line.starts_with("Output "))
            break;
        if (inModes) {
            if (!collectMode(line, modesIndent, state))
                break;
            continue;
        }
        if (line.contains("Current mode:")) {
            applyModeLine(state, line);
        } else if (line.contains("Variable refresh rate:")) {
            applyVrrLine(state, line);
        } else if (line.contains("Available modes:")) {
            inModes = true;
            modesIndent = indentation(line);
        }
    }
    return state;
}

std::optional<double> modeRefresh(std::string_view mode) {
    const auto separator = mode.find('@');
    if (separator == std::string_view::npos)
        return std::nullopt;
    auto text = mode.substr(separator + 1);
    const auto space = text.find(' ');
    if (space != std::string_view::npos)
        text = text.substr(0, space);
    double value{};
    const auto [pointer, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || pointer != text.data() + text.size())
        return std::nullopt;
    return value;
}

std::optional<DisplayDefaults> displayDefaults(const OutputState& state) {
    if (state.name.empty() || state.modes.empty())
        return std::nullopt;
    DisplayDefaults defaults;
    defaults.output = state.name;
    double highest{-1.0};
    double closest{1e9};
    for (const auto& mode : state.modes) {
        const auto refresh = modeRefresh(mode);
        if (!refresh)
            continue;
        if (*refresh > highest) {
            highest = *refresh;
            defaults.acMode = mode;
        }
        const double distance = std::abs(*refresh - 60.0);
        if (distance < closest ||
            (distance == closest && *refresh > modeRefresh(defaults.batteryMode).value_or(0.0))) {
            closest = distance;
            defaults.batteryMode = mode;
        }
    }
    if (defaults.acMode.empty())
        return std::nullopt;
    if (defaults.batteryMode.empty())
        defaults.batteryMode = defaults.acMode;
    return defaults;
}

std::expected<OutputState, Error> currentOutput(std::string_view outputName) {
    const std::array<std::string, 3> command{"niri", "msg", "outputs"};
    const auto captured = runCaptured(command);
    if (!captured || captured->status != 0)
        return std::unexpected(Error::NotFound);
    auto state = parseOutputs(captured->text, outputName);
    if (state.name.empty() && state.modeLine.empty())
        return std::unexpected(Error::NotFound);
    return state;
}

}
