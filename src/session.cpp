#include "niri-powerctl/session.hpp"

#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace niri_powerctl {
namespace {

std::expected<void, Error> writeAll(int descriptor, std::string_view content) {
    std::size_t offset{0};
    while (offset < content.size()) {
        const auto written = ::write(descriptor, content.data() + offset, content.size() - offset);
        if (written < 0) {
            if (errno == EINTR)
                continue;
            return std::unexpected(Error::Io);
        }
        offset += static_cast<std::size_t>(written);
    }
    return {};
}

struct TempFile {
    int descriptor{-1};
    std::filesystem::path path;

    ~TempFile() {
        if (descriptor >= 0)
            ::close(descriptor);
        if (!path.empty()) {
            std::error_code error;
            std::filesystem::remove(path, error);
        }
    }

    void close() {
        if (descriptor >= 0) {
            ::close(descriptor);
            descriptor = -1;
        }
    }

    void discard() {
        close();
        if (!path.empty()) {
            std::error_code error;
            std::filesystem::remove(path, error);
            path.clear();
        }
    }
};

}

std::string sessionContent(bool eco, std::span<const std::string> nodes) {
    if (!eco)
        return {};
    std::string text{"// managed by niri-powerctl: eco\ndebug {\n"};
    for (const auto& node : nodes) {
        text += "    ignore-drm-device \"";
        text += node;
        text += "\"\n";
    }
    text += "}\n";
    return text;
}

std::expected<void, Error>
sessionWrite(const std::filesystem::path& include, bool eco, std::span<const std::string> nodes) {
    const std::string content = sessionContent(eco, nodes);
    auto directory = include.parent_path();
    if (directory.empty())
        directory = ".";
    const std::string base = include.filename().string();

    TempFile temp;
    for (int attempt = 0; attempt < 64; ++attempt) {
        temp.path = directory /
                    (base + ".tmp." + std::to_string(::getpid()) + "." + std::to_string(attempt));
        temp.descriptor = ::open(temp.path.c_str(),
                                 O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
                                 S_IRUSR | S_IWUSR);
        if (temp.descriptor >= 0)
            break;
        if (errno != EEXIST)
            return std::unexpected(Error::Io);
    }
    if (temp.descriptor < 0)
        return std::unexpected(Error::Io);

    if (!writeAll(temp.descriptor, content)) {
        temp.discard();
        return std::unexpected(Error::Io);
    }
    if (::fsync(temp.descriptor) != 0) {
        temp.discard();
        return std::unexpected(Error::Io);
    }
    if (::close(temp.descriptor) != 0) {
        temp.descriptor = -1;
        temp.discard();
        return std::unexpected(Error::Io);
    }
    temp.descriptor = -1;
    if (::rename(temp.path.c_str(), include.c_str()) != 0) {
        temp.discard();
        return std::unexpected(Error::Io);
    }
    temp.path.clear();
    return {};
}

bool sessionIsEco(const std::filesystem::path& include) {
    std::ifstream file{include};
    if (!file.is_open())
        return false;
    std::string line;
    while (std::getline(file, line)) {
        if (line.contains("managed by niri-powerctl: eco") || line.contains("ignore-drm-device"))
            return true;
    }
    return false;
}

std::filesystem::path sessionIncludePath() {
    if (const char* configHome = std::getenv("XDG_CONFIG_HOME");
        configHome != nullptr && *configHome != '\0')
        return std::filesystem::path{configHome} / "niri" / "power-mode.kdl";
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0')
        return std::filesystem::path{home} / ".config" / "niri" / "power-mode.kdl";
    return {};
}

}
