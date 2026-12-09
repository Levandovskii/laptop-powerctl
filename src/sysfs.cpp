#include "laptop-powerctl/sysfs.hpp"

#include <array>
#include <cerrno>
#include <fcntl.h>
#include <fstream>
#include <string>
#include <unistd.h>

namespace laptop_powerctl {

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

}
