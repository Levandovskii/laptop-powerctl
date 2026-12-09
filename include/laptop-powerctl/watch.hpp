#pragma once

#include <sys/types.h>

#include <chrono>
#include <csignal>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "laptop-powerctl/config.hpp"
#include "laptop-powerctl/error.hpp"
#include "laptop-powerctl/power.hpp"

namespace laptop_powerctl {

struct WatchIo {
    std::function<PowerSource()> readSource;
    std::function<std::expected<std::string, Error>()> readProfile;
    std::function<std::expected<void, Error>(PowerSource, const Config&)> apply;
    std::function<std::expected<Config, Error>()> reloadConfig;
    std::function<void(std::chrono::milliseconds)> sleep;
    volatile sig_atomic_t* stopFlag{nullptr};
    volatile sig_atomic_t* reloadRequested{nullptr};
    bool failFast{false};
};

std::expected<void, Error> watchRun(Config config, WatchIo& watchIo, int maxTicks);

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

std::expected<std::filesystem::path, Error> watchLockPath();
std::optional<pid_t> watchRunning(const std::filesystem::path& lockPath);
std::expected<void, Error> watchReload(const std::filesystem::path& lockPath);
std::expected<void, Error> runWatch(Config config,
                                    const std::vector<std::filesystem::path>& layers,
                                    const std::filesystem::path& sysfsRoot,
                                    bool once);

}
