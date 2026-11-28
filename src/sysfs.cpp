#include "npowerctl/sysfs.hpp"

#include <fstream>
#include <iterator>
#include <string>

namespace npowerctl {

std::expected<std::string, Error> readSysfs(const std::filesystem::path& root,
                                            std::string_view relativePath) {
    const auto path = root / relativePath;
    std::ifstream file{path, std::ios::binary};
    if (!file.is_open())
        return std::unexpected(Error::NotFound);
    std::string content{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    if (file.bad())
        return std::unexpected(Error::Io);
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

} // namespace npowerctl
