#pragma once

#include <csignal>
#include <expected>
#include <filesystem>
#include <functional>
#include <string>

#include "npowerctl/config.hpp"
#include "npowerctl/error.hpp"
#include "npowerctl/power.hpp"

namespace npowerctl {

struct WatchIo {
    std::function<PowerSource()> readSource;
    std::function<std::expected<std::string, Error>()> readProfile;
    std::function<std::expected<void, Error>(PowerSource)> apply;
    std::function<void(std::chrono::milliseconds)> sleep;
    volatile sig_atomic_t* stopFlag{nullptr};
    volatile sig_atomic_t* reloadRequested{nullptr};
    bool failFast{false};
};

std::expected<void, Error> watchRun(const Config& config, WatchIo& watchIo, int maxTicks);

class WatchLock {
  public:
    static std::expected<WatchLock, Error> acquire(const std::filesystem::path& path);

    WatchLock(WatchLock&& other) noexcept;
    WatchLock& operator=(WatchLock&& other) noexcept = delete;
    WatchLock(const WatchLock&) = delete;
    WatchLock& operator=(const WatchLock&) = delete;
    ~WatchLock();

  private:
    WatchLock(int descriptor, std::filesystem::path path);

    int m_descriptor{-1};
    std::filesystem::path m_path;
};

std::filesystem::path watchLockPath();
std::optional<pid_t> watchRunning(const std::filesystem::path& lockPath);
std::expected<void, Error> watchReload(const std::filesystem::path& lockPath);
std::expected<void, Error>
runWatch(const Config& config, const std::filesystem::path& sysfsRoot, bool once);

} // namespace npowerctl
