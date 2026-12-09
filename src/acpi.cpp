#include "laptop-powerctl/acpi.hpp"

#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <filesystem>
#include <print>
#include <string>
#include <unistd.h>

#include "laptop-powerctl/exec.hpp"

namespace laptop_powerctl {
namespace {

constexpr std::size_t PATH_LIMIT{64};
constexpr std::size_t SEGMENT_LIMIT{4};
constexpr std::size_t RESULT_LIMIT{256};

bool isSpace(char symbol) {
    return std::isspace(static_cast<unsigned char>(symbol)) != 0;
}

bool isPathSymbol(char symbol) {
    return (symbol >= 'A' && symbol <= 'Z') || (symbol >= '0' && symbol <= '9') || symbol == '_';
}

std::string_view trim(std::string_view text) {
    while (!text.empty() && isSpace(text.front()))
        text.remove_prefix(1);
    while (!text.empty() && isSpace(text.back()))
        text.remove_suffix(1);
    return text;
}

std::expected<void, Error> writeRequest(const std::filesystem::path& target,
                                        std::string_view request) {
    const int descriptor = ::open(target.c_str(), O_WRONLY | O_APPEND | O_CLOEXEC);
    if (descriptor < 0)
        return std::unexpected(Error::Io);
    std::size_t offset{0};
    while (offset < request.size()) {
        const ssize_t written =
            ::write(descriptor, request.data() + offset, request.size() - offset);
        if (written < 0) {
            if (errno == EINTR)
                continue;
            ::close(descriptor);
            return std::unexpected(Error::Io);
        }
        offset += static_cast<std::size_t>(written);
    }
    ::close(descriptor);
    return {};
}

std::expected<std::string, Error> readResult(const std::filesystem::path& target) {
    const int descriptor = ::open(target.c_str(), O_RDONLY | O_CLOEXEC);
    if (descriptor < 0)
        return std::unexpected(Error::Io);
    std::array<char, RESULT_LIMIT> buffer{};
    const ssize_t length = ::read(descriptor, buffer.data(), buffer.size());
    ::close(descriptor);
    if (length < 0)
        return std::unexpected(Error::Io);
    std::string result;
    result.reserve(static_cast<std::size_t>(length));
    for (ssize_t index = 0; index < length; ++index) {
        const char symbol = buffer[static_cast<std::size_t>(index)];
        if (symbol != '\0')
            result.push_back(symbol);
    }
    return result;
}

}

bool acpiCallAvailable(const GpuPaths& paths) {
    std::error_code error;
    return std::filesystem::exists(paths.procRoot / "acpi/call", error);
}

std::expected<void, Error> acpiCallEnsure(const GpuPaths& paths) {
    if (acpiCallAvailable(paths))
        return {};
    const std::array<std::string, 2> command{paths.modprobePath.string(), "acpi_call"};
    const auto status = runCommandStatus(command, std::chrono::milliseconds{30000});
    if (status && *status == 0 && acpiCallAvailable(paths))
        return {};
    std::println(stderr, "cannot load acpi_call; install sys-power/acpi_call");
    return std::unexpected(Error::Unsupported);
}

bool acpiPathValid(std::string_view path) {
    if (path.size() < 2 || path.size() > PATH_LIMIT || path.front() != '\\')
        return false;
    std::size_t segment{0};
    for (std::size_t index = 1; index < path.size(); ++index) {
        const char symbol = path[index];
        if (symbol == '.') {
            if (segment == 0)
                return false;
            segment = 0;
            continue;
        }
        if (segment >= SEGMENT_LIMIT || !isPathSymbol(symbol))
            return false;
        ++segment;
    }
    return segment > 0;
}

std::expected<void, Error>
acpiCall(const GpuPaths& paths, std::string_view path, std::string_view method) {
    if (method != "._OFF" && method != "._ON")
        return std::unexpected(Error::Unsupported);
    const auto target = paths.procRoot / "acpi/call";
    std::string request{path};
    request += method;
    const auto written = writeRequest(target, request);
    if (!written)
        return written;
    const auto result = readResult(target);
    if (!result)
        return std::unexpected(result.error());
    const auto value = trim(*result);
    if (value.contains("Error"))
        return std::unexpected(Error::Unsupported);
    const auto code = value.substr(0, value.find_first_of(" \t\r\n"));
    if (code != "0x0" && code != "0x00" && code != "0x02")
        return std::unexpected(Error::Unsupported);
    return {};
}

}
