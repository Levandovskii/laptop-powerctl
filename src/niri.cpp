#include "powerctl/niri.hpp"

#include <array>
#include <charconv>
#include <string>

#include "powerctl/exec.hpp"

namespace powerctl {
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
    const auto at = line.find('@');
    if (at == std::string_view::npos)
        return std::nullopt;
    auto rest = line.substr(at + 1);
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
    const auto at = line.find('@');
    if (at == std::string_view::npos)
        return {};
    auto left = trimView(line.substr(0, at));
    auto right = line.substr(at + 1);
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
        if (outputName.empty() || lines[index].find(outputName) != std::string_view::npos) {
            headerIndex = index;
            break;
        }
    }
    if (headerIndex == lines.size())
        return state;

    const auto header = lines[headerIndex];
    if (const auto open = header.rfind('('); open != std::string_view::npos) {
        if (const auto close = header.rfind(')'); close != std::string_view::npos && close > open)
            state.name = std::string{header.substr(open + 1, close - open - 1)};
    }

    std::size_t modesIndent{0};
    bool inModes{false};
    for (std::size_t index = headerIndex + 1; index < lines.size(); ++index) {
        const auto line = lines[index];
        if (line.starts_with("Output "))
            break;
        if (inModes) {
            if (line.empty() || indentation(line) <= modesIndent)
                break;
            const auto entry = trimView(line);
            const auto space = entry.find(' ');
            state.modes.emplace_back(entry.substr(0, space));
            continue;
        }
        if (const auto mode = line.find("Current mode:"); mode != std::string_view::npos) {
            state.modeLine = std::string{trimView(line.substr(mode + std::string_view{"Current mode:"}.size()))};
            state.mode = normalizeMode(state.modeLine);
            state.refreshHz = parseRefresh(state.modeLine);
            continue;
        }
        if (const auto vrr = line.find("Variable refresh rate:");
            vrr != std::string_view::npos) {
            const auto value = line.substr(vrr + std::string_view{"Variable refresh rate:"}.size());
            state.vrrSupported = value.find("supported") != std::string_view::npos;
            state.vrrEnabled = value.find("enabled") != std::string_view::npos &&
                               value.find("disabled") == std::string_view::npos;
            continue;
        }
        if (line.find("Available modes:") != std::string_view::npos) {
            inModes = true;
            modesIndent = indentation(line);
        }
    }
    return state;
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
