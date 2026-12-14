#include "laptop-powerctl/sysfs.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <fcntl.h>
#include <fstream>
#include <string>
#include <unistd.h>

namespace laptop_powerctl {
namespace {

constexpr std::size_t MAX_NAME_LENGTH{64};

}

std::expected<std::string, Error> readSysfs(const std::filesystem::path& root,
                                            std::string_view relativePath) {
    const auto path = root / relativePath;
    const int descriptor = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (descriptor < 0)
        return std::unexpected(errno == ENOENT ? Error::NotFound : Error::Io);
    std::string content;
    std::array<char, 4096> buffer{};
    while (true) {
        const ssize_t length = ::read(descriptor, buffer.data(), buffer.size());
        if (length > 0) {
            content.append(buffer.data(), static_cast<std::size_t>(length));
            continue;
        }
        if (length == 0)
            break;
        if (errno == EINTR)
            continue;
        ::close(descriptor);
        return std::unexpected(Error::Io);
    }
    ::close(descriptor);
    while (!content.empty() &&
           (content.back() == '\n' || content.back() == '\r' || content.back() == ' '))
        content.pop_back();
    return content;
}

std::expected<void, Error> writeSysfs(const std::filesystem::path& root,
                                      std::string_view relativePath,
                                      std::string_view value) {
    const auto path = root / relativePath;
    std::ofstream file{path, std::ios::binary | std::ios::trunc};
    if (!file.is_open())
        return std::unexpected(Error::NotFound);
    file.write(value.data(), static_cast<std::streamsize>(value.size()));
    file.flush();
    if (!file)
        return std::unexpected(Error::Io);
    return {};
}

bool sysfsExists(const std::filesystem::path& root, std::string_view relativePath) {
    std::error_code error;
    return std::filesystem::exists(root / relativePath, error);
}

std::optional<int> parseInt(std::string_view text) {
    int value{};
    const auto [pointer, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || pointer != text.data() + text.size())
        return std::nullopt;
    return value;
}

std::optional<int> sysfsReadInt(const std::filesystem::path& root, std::string_view relativePath) {
    const auto text = readSysfs(root, relativePath);
    if (!text)
        return std::nullopt;
    return parseInt(*text);
}

std::vector<std::string> sysfsEntryNames(const std::filesystem::path& directory) {
    std::vector<std::string> names;
    std::error_code error;
    std::filesystem::directory_iterator iterator{directory, error};
    if (error)
        return names;
    for (const auto& entry : iterator)
        names.push_back(entry.path().filename().string());
    std::ranges::sort(names);
    return names;
}

bool sysfsNameValid(std::string_view name, std::string_view extraChars) {
    if (name.empty() || name.size() > MAX_NAME_LENGTH || name.front() == '.')
        return false;
    return std::ranges::all_of(name, [extraChars](char symbol) {
        return (symbol >= 'a' && symbol <= 'z') || (symbol >= 'A' && symbol <= 'Z') ||
               (symbol >= '0' && symbol <= '9') ||
               extraChars.find(symbol) != std::string_view::npos;
    });
}

}
