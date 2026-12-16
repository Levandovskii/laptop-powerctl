#include "laptop-powerctl/gpu.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <format>
#include <optional>
#include <print>
#include <set>
#include <string>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

#include "laptop-powerctl/acpi.hpp"
#include "laptop-powerctl/exec.hpp"
#include "laptop-powerctl/log.hpp"
#include "laptop-powerctl/sysfs.hpp"

namespace laptop_powerctl {
namespace {

constexpr auto HELPER_TIMEOUT = std::chrono::milliseconds{30000};
constexpr auto DRAW_TIMEOUT = std::chrono::milliseconds{500};
constexpr auto POWER_TIMEOUT = std::chrono::milliseconds{3000};
constexpr auto POWER_POLL = std::chrono::milliseconds{50};

volatile sig_atomic_t gChildPid{0};
volatile sig_atomic_t gChildGroup{0};

void forwardSignal(int signalNumber) {
    const auto pid = static_cast<pid_t>(gChildPid);
    if (pid <= 0)
        return;
    if (gChildGroup != 0)
        kill(-pid, signalNumber);
    else
        kill(pid, signalNumber);
}

void recordChild(pid_t pid, bool ownGroup) {
    gChildPid = static_cast<sig_atomic_t>(pid);
    gChildGroup = ownGroup ? 1 : 0;
}

void clearChild([[maybe_unused]] pid_t pid, [[maybe_unused]] bool ownGroup) {
    sigset_t blocked{};
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGINT);
    sigaddset(&blocked, SIGTERM);
    sigset_t previous{};
    sigprocmask(SIG_BLOCK, &blocked, &previous);
    gChildPid = 0;
    gChildGroup = 0;
    sigprocmask(SIG_SETMASK, &previous, nullptr);
}

bool isNumeric(std::string_view text) {
    return !text.empty() &&
           std::ranges::all_of(text, [](char symbol) { return symbol >= '0' && symbol <= '9'; });
}

std::string_view trimSpaces(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0)
        text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0)
        text.remove_suffix(1);
    return text;
}

std::vector<std::string_view> spaceSeparated(std::string_view line) {
    std::vector<std::string_view> fields;
    std::size_t position{0};
    while (position < line.size()) {
        while (position < line.size() && line[position] == ' ')
            ++position;
        const auto start = position;
        while (position < line.size() && line[position] != ' ')
            ++position;
        if (position > start)
            fields.push_back(line.substr(start, position - start));
    }
    return fields;
}

GpuVendor vendorFromId(std::string_view identifier) {
    if (identifier == "0x10de")
        return GpuVendor::Nvidia;
    if (identifier == "0x1002")
        return GpuVendor::Amd;
    return GpuVendor::None;
}

GpuPowerState powerStateFrom(std::string_view text) {
    if (text == "D0")
        return GpuPowerState::D0;
    if (text == "D1")
        return GpuPowerState::D1;
    if (text == "D2")
        return GpuPowerState::D2;
    if (text == "D3hot")
        return GpuPowerState::D3hot;
    if (text == "D3cold")
        return GpuPowerState::D3cold;
    return GpuPowerState::Unknown;
}

bool nvidiaRuntimeD3(const GpuPaths& paths, const std::filesystem::path& pciPath) {
    if (pciPath.empty())
        return false;
    const auto relative =
        std::filesystem::path{"driver/nvidia/gpus"} / pciPath.filename() / "power";
    const auto text = readSysfs(paths.procRoot, relative.string());
    if (!text)
        return false;
    const auto line = text->find("Runtime D3 status:");
    if (line == std::string::npos)
        return false;
    const auto rest = std::string_view{*text}.substr(line);
    return rest.contains("Enabled") && !rest.contains("Not supported");
}

std::optional<dev_t> drmDeviceNumber(const GpuPaths& paths, const std::filesystem::path& node) {
    if (const auto text = readSysfs(node, "dev")) {
        const auto colon = text->find(':');
        if (colon != std::string::npos) {
            const auto majorText = std::string_view{*text}.substr(0, colon);
            const auto minorText = std::string_view{*text}.substr(colon + 1);
            unsigned int major{};
            unsigned int minor{};
            const auto [majorEnd, majorError] =
                std::from_chars(majorText.data(), majorText.data() + majorText.size(), major);
            const auto [minorEnd, minorError] =
                std::from_chars(minorText.data(), minorText.data() + minorText.size(), minor);
            if (majorError == std::errc{} && minorError == std::errc{} &&
                majorEnd == majorText.data() + majorText.size() &&
                minorEnd == minorText.data() + minorText.size())
                return makedev(major, minor);
        }
    }
    struct stat info{};
    const auto device = paths.devRoot / "dri" / node.filename();
    if (::stat(device.c_str(), &info) == 0)
        return info.st_rdev;
    return std::nullopt;
}

std::expected<std::set<dev_t>, Error> drmDeviceNumbers(const GpuPaths& paths,
                                                       const GpuDevice& device) {
    std::set<dev_t> numbers;
    if (device.pciPath.empty())
        return numbers;
    std::error_code error;
    std::filesystem::directory_iterator iterator{paths.sysfsRoot / "class/drm", error};
    if (error)
        return std::unexpected(Error::Io);
    for (const auto& entry : iterator) {
        std::error_code linkError;
        const auto target = std::filesystem::weakly_canonical(entry.path() / "device", linkError);
        if (linkError || target != device.pciPath)
            continue;
        if (const auto number = drmDeviceNumber(paths, entry.path()))
            numbers.insert(*number);
    }
    return numbers;
}

std::optional<dev_t> characterDeviceNumber(const std::filesystem::path& node) {
    struct stat info{};
    if (::stat(node.c_str(), &info) != 0 || !S_ISCHR(info.st_mode))
        return std::nullopt;
    return info.st_rdev;
}

void nvidiaDeviceNumbers(const GpuPaths& paths, std::set<dev_t>& numbers) {
    std::error_code error;
    std::filesystem::directory_iterator iterator{paths.devRoot, error};
    if (error)
        return;
    for (const auto& entry : iterator) {
        if (!entry.path().filename().string().starts_with("nvidia"))
            continue;
        if (const auto number = characterDeviceNumber(entry.path()))
            numbers.insert(*number);
        std::error_code typeError;
        if (!entry.is_directory(typeError) || typeError)
            continue;
        std::error_code nestedError;
        std::filesystem::directory_iterator nested{entry.path(), nestedError};
        if (nestedError)
            continue;
        for (const auto& child : nested) {
            if (const auto number = characterDeviceNumber(child.path()))
                numbers.insert(*number);
        }
    }
}

bool pidHoldsGpuDevice(const std::filesystem::path& fdDirectory, const std::set<dev_t>& numbers) {
    const int descriptor =
        ::open(fdDirectory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (descriptor < 0)
        return false;
    DIR* directory = ::fdopendir(descriptor);
    if (directory == nullptr) {
        ::close(descriptor);
        return false;
    }
    bool held = false;
    while (!held) {
        const dirent* entry = ::readdir(directory);
        if (entry == nullptr)
            break;
        if (entry->d_name[0] == '.')
            continue;
        struct stat info{};
        if (::fstatat(descriptor, entry->d_name, &info, 0) != 0)
            continue;
        held = S_ISCHR(info.st_mode) && numbers.contains(info.st_rdev);
    }
    ::closedir(directory);
    return held;
}

std::expected<void, Error> callHelper(const GpuPaths& paths,
                                      std::span<const std::string> operations,
                                      bool dryRun,
                                      std::string_view dryRunLine) {
    std::vector<std::string> args;
    args.reserve(operations.size() + 1);
    args.push_back(paths.helperPath.string());
    args.insert(args.end(), operations.begin(), operations.end());
    if (dryRun) {
        printPlan("would {}", dryRunLine);
        return {};
    }
    const int status = runCommandInherit(args, HELPER_TIMEOUT);
    if (status == 0)
        return {};
    if (status == 3)
        return std::unexpected(Error::Busy);
    if (status == 4)
        return std::unexpected(Error::Unsupported);
    if (status == 2)
        return std::unexpected(Error::Invalid);
    return std::unexpected(Error::Spawn);
}

}

std::vector<std::string> unloadOrder() {
    return {"nvidia_drm", "nvidia_uvm", "nvidia_modeset", "nvidia"};
}

std::vector<std::string> loadOrder() {
    return {"nvidia_drm", "nvidia_uvm"};
}

std::vector<std::filesystem::path> pciFunctions(const std::filesystem::path& devices,
                                                std::string_view slot) {
    std::vector<std::filesystem::path> functions;
    std::error_code error;
    std::filesystem::directory_iterator iterator{devices, error};
    if (error)
        return functions;
    for (const auto& entry : iterator) {
        const auto name = entry.path().filename().string();
        if (name.size() <= slot.size() + 1 || !name.starts_with(slot) || name[slot.size()] != '.')
            continue;
        functions.push_back(entry.path());
    }
    std::ranges::sort(functions, {}, [](const auto& path) { return path.filename().string(); });
    return functions;
}

std::filesystem::path canonicalDevicePath(const std::filesystem::path& device) {
    std::error_code error;
    const auto canonical = std::filesystem::weakly_canonical(device, error);
    return error ? device : canonical;
}

constexpr std::size_t RECORD_LIMIT{8192};
constexpr std::size_t FUNCTION_LIMIT{32};

bool pciNameValid(std::string_view name) {
    if (name.empty() || name.size() > 64 || name.front() == '.' || name.back() == '.' ||
        name.contains("..") || !name.contains(':') || !name.contains('.'))
        return false;
    return std::ranges::all_of(name, [](char symbol) {
        return (symbol >= '0' && symbol <= '9') || (symbol >= 'a' && symbol <= 'f') ||
               (symbol >= 'A' && symbol <= 'F') || symbol == ':' || symbol == '.';
    });
}

std::filesystem::path gpuOffRecordPath(const GpuPaths& paths) {
    return paths.runDir / "gpu-off";
}

std::optional<std::string> readRecordText(const GpuPaths& paths) {
    const auto path = gpuOffRecordPath(paths);
    const int descriptor = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (descriptor < 0)
        return std::nullopt;
    struct stat info{};
    if (::fstat(descriptor, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size < 0 ||
        std::cmp_greater(info.st_size, RECORD_LIMIT)) {
        ::close(descriptor);
        return std::nullopt;
    }
    std::string text;
    std::array<char, 256> buffer{};
    while (true) {
        const ssize_t length = ::read(descriptor, buffer.data(), buffer.size());
        if (length > 0) {
            text.append(buffer.data(), static_cast<std::size_t>(length));
            if (text.size() > RECORD_LIMIT) {
                ::close(descriptor);
                return std::nullopt;
            }
            continue;
        }
        if (length == 0)
            break;
        if (errno == EINTR)
            continue;
        ::close(descriptor);
        return std::nullopt;
    }
    ::close(descriptor);
    return text;
}

struct GpuOffRecordFields {
    bool acpi{false};
    bool vendor{false};
    bool pci{false};
    bool bridge{false};
    bool functions{false};
};

bool parseFunctionList(std::string_view value, std::vector<std::string>& functionNames) {
    if (value.empty())
        return false;
    std::size_t start{0};
    while (start <= value.size()) {
        const auto comma = value.find(',', start);
        const auto name = value.substr(
            start, comma == std::string_view::npos ? value.size() - start : comma - start);
        if (!pciNameValid(name) || functionNames.size() >= FUNCTION_LIMIT)
            return false;
        if (std::ranges::find(functionNames, std::string{name}) != functionNames.end())
            return false;
        functionNames.emplace_back(name);
        if (comma == std::string_view::npos)
            break;
        start = comma + 1;
    }
    return true;
}

bool parseRecordVendor(GpuOffRecord& record, GpuOffRecordFields& fields, std::string_view value) {
    if (fields.vendor)
        return false;
    if (value == "nvidia")
        record.vendor = GpuVendor::Nvidia;
    else if (value == "amd")
        record.vendor = GpuVendor::Amd;
    else
        return false;
    fields.vendor = true;
    return true;
}

bool parseRecordPci(GpuOffRecord& record, GpuOffRecordFields& fields, std::string_view value) {
    if (fields.pci || !pciNameValid(value))
        return false;
    record.pciName = std::string{value};
    fields.pci = true;
    return true;
}

bool parseRecordBridge(GpuOffRecord& record, GpuOffRecordFields& fields, std::string_view value) {
    if (fields.bridge || (!value.empty() && !pciNameValid(value)))
        return false;
    record.bridgeName = std::string{value};
    fields.bridge = true;
    return true;
}

bool parseRecordFunctions(GpuOffRecord& record,
                          GpuOffRecordFields& fields,
                          std::string_view value) {
    if (fields.functions || !parseFunctionList(value, record.functionNames))
        return false;
    fields.functions = true;
    return true;
}

bool parseRecordField(GpuOffRecord& record,
                      GpuOffRecordFields& fields,
                      std::string_view key,
                      std::string_view value) {
    if (key == "acpi") {
        if (fields.acpi || !acpiPathValid(value))
            return false;
        record.acpiPath = std::string{value};
        fields.acpi = true;
        return true;
    }
    if (key == "vendor")
        return parseRecordVendor(record, fields, value);
    if (key == "pci")
        return parseRecordPci(record, fields, value);
    if (key == "bridge")
        return parseRecordBridge(record, fields, value);
    if (key == "functions")
        return parseRecordFunctions(record, fields, value);
    return false;
}

bool parseRecordLine(GpuOffRecord& record, GpuOffRecordFields& fields, std::string_view line) {
    if (line.empty() || line.back() == '\r')
        return false;
    const auto equals = line.find('=');
    if (equals == std::string_view::npos)
        return false;
    return parseRecordField(record, fields, line.substr(0, equals), line.substr(equals + 1));
}

bool validRecordFunctions(const GpuOffRecord& record) {
    if (!record.bridgeName.empty() && record.bridgeName == record.pciName)
        return false;
    const auto dot = record.pciName.rfind('.');
    const auto prefix = record.pciName.substr(0, dot + 1);
    return std::ranges::all_of(record.functionNames, [&](const auto& name) {
        return name == record.pciName || name.starts_with(prefix);
    });
}

std::optional<GpuOffRecord> parseGpuOffRecord(std::string_view text) {
    GpuOffRecord record;
    GpuOffRecordFields fields;
    std::size_t offset{0};
    while (offset < text.size()) {
        const auto end = text.find('\n', offset);
        const auto line = text.substr(
            offset, end == std::string_view::npos ? text.size() - offset : end - offset);
        offset = end == std::string_view::npos ? text.size() : end + 1;
        if (!parseRecordLine(record, fields, line))
            return std::nullopt;
    }
    if (!fields.acpi || !fields.vendor || !fields.pci || !fields.functions)
        return std::nullopt;
    if (!validRecordFunctions(record))
        return std::nullopt;
    return record;
}

std::expected<void, Error> writeRecordText(const GpuPaths& paths, std::string_view text) {
    std::error_code error;
    std::filesystem::create_directories(paths.runDir, error);
    if (error)
        return std::unexpected(Error::Io);
    const auto path = gpuOffRecordPath(paths);
    const int descriptor =
        ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (descriptor < 0)
        return std::unexpected(Error::Io);
    struct stat info{};
    if (::fstat(descriptor, &info) != 0 || !S_ISREG(info.st_mode) ||
        ::fchmod(descriptor, 0644) != 0) {
        ::close(descriptor);
        return std::unexpected(Error::Io);
    }
    std::size_t offset{0};
    while (offset < text.size()) {
        const ssize_t written = ::write(descriptor, text.data() + offset, text.size() - offset);
        if (written < 0) {
            if (errno == EINTR)
                continue;
            ::close(descriptor);
            return std::unexpected(Error::Io);
        }
        offset += static_cast<std::size_t>(written);
    }
    if (::close(descriptor) != 0)
        return std::unexpected(Error::Io);
    return {};
}

std::expected<GpuDevice, Error> detectPciDevice(const GpuPaths& paths) {
    const auto devices = paths.sysfsRoot / "bus/pci/devices";
    std::error_code error;
    std::filesystem::directory_iterator iterator{devices, error};
    if (error) {
        if (error == std::errc::no_such_file_or_directory)
            return std::unexpected(Error::NotFound);
        return std::unexpected(Error::Io);
    }
    std::vector<std::filesystem::path> candidates;
    for (const auto& entry : iterator) {
        const auto classText = readSysfs(entry.path(), "class");
        if (!classText || !classText->starts_with("0x03"))
            continue;
        const auto bootText = readSysfs(entry.path(), "boot_vga");
        if (bootText && *bootText == "1")
            continue;
        candidates.push_back(entry.path());
    }
    if (candidates.empty())
        return std::unexpected(Error::NotFound);
    if (candidates.size() > 1)
        return std::unexpected(Error::Ambiguous);
    GpuDevice device;
    device.pciPath = canonicalDevicePath(candidates.front());
    if (const auto vendorText = readSysfs(device.pciPath, "vendor"))
        device.vendor = vendorFromId(*vendorText);
    if (const auto status = readSysfs(device.pciPath, "power/runtime_status"))
        device.runtimeStatus = *status;
    if (const auto acpiPath = readSysfs(device.pciPath, "firmware_node/path"))
        device.acpiPath = *acpiPath;
    if (const auto powerState = readSysfs(device.pciPath, "power_state"))
        device.power = powerStateFrom(*powerState);
    if (device.vendor == GpuVendor::Nvidia)
        device.runtimeD3 = nvidiaRuntimeD3(paths, device.pciPath);
    const auto name = device.pciPath.filename().string();
    device.functions = pciFunctions(devices, name.substr(0, name.rfind('.')));
    return device;
}

void findDrmNodes(const GpuPaths& paths, GpuDevice& device) {
    std::error_code error;
    const auto drm = paths.sysfsRoot / "class/drm";
    std::filesystem::directory_iterator iterator{drm, error};
    if (error)
        return;
    for (const auto& entry : iterator) {
        const auto name = entry.path().filename().string();
        const auto link = entry.path() / "device";
        std::error_code linkError;
        const auto target = std::filesystem::weakly_canonical(link, linkError);
        if (linkError || target != device.pciPath)
            continue;
        if (name.starts_with("renderD") && device.renderNode.empty())
            device.renderNode = "/dev/dri/" + name;
        if (name.starts_with("card") && device.cardNode.empty())
            device.cardNode = "/dev/dri/" + name;
    }
}

std::expected<GpuDevice, Error> gpuDetect(const GpuPaths& paths) {
    const auto detected = detectPciDevice(paths);
    if (!detected) {
        if (detected.error() != Error::NotFound)
            return std::unexpected(detected.error());
        const auto record = gpuOffRecordLoad(paths);
        if (!record)
            return std::unexpected(Error::NotFound);
        GpuDevice device;
        device.vendor = record->vendor;
        device.power = GpuPowerState::D3cold;
        const auto devices = paths.sysfsRoot / "bus/pci/devices";
        if (record->bridgeName.empty())
            device.pciPath = canonicalDevicePath(devices / record->pciName);
        else
            device.pciPath = canonicalDevicePath(devices / record->bridgeName / record->pciName);
        device.functions.reserve(record->functionNames.size());
        for (const auto& name : record->functionNames)
            device.functions.push_back(devices / name);
        device.acpiPath = record->acpiPath;
        return device;
    }
    GpuDevice device = *detected;
    findDrmNodes(paths, device);
    return device;
}

std::expected<void, Error> gpuOffRecordSave(const GpuPaths& paths, const GpuDevice& device) {
    if (device.vendor != GpuVendor::Nvidia && device.vendor != GpuVendor::Amd)
        return std::unexpected(Error::Invalid);
    if (!acpiPathValid(device.acpiPath))
        return std::unexpected(Error::Invalid);
    const auto pciName = device.pciPath.filename().string();
    if (!pciNameValid(pciName) || device.functions.empty() ||
        device.functions.size() > FUNCTION_LIMIT)
        return std::unexpected(Error::Invalid);
    std::string functions;
    for (const auto& function : device.functions) {
        const auto name = function.filename().string();
        if (!pciNameValid(name))
            return std::unexpected(Error::Invalid);
        if (!functions.empty())
            functions += ',';
        functions += name;
    }
    const auto parentName = device.pciPath.parent_path().filename().string();
    const std::string bridgeName =
        pciNameValid(parentName) && parentName != pciName ? parentName : std::string{};
    std::string text = std::format(
        "acpi={}\nvendor={}\npci={}\n", device.acpiPath, gpuVendorName(device.vendor), pciName);
    if (!bridgeName.empty())
        text += std::format("bridge={}\n", bridgeName);
    text += std::format("functions={}\n", functions);
    if (!parseGpuOffRecord(text))
        return std::unexpected(Error::Invalid);
    return writeRecordText(paths, text);
}

std::optional<GpuOffRecord> gpuOffRecordLoad(const GpuPaths& paths) {
    const auto text = readRecordText(paths);
    if (!text)
        return std::nullopt;
    return parseGpuOffRecord(*text);
}

bool gpuOffRecordExists(const GpuPaths& paths) {
    struct stat info{};
    return ::lstat(gpuOffRecordPath(paths).c_str(), &info) == 0;
}

std::expected<void, Error> gpuOffRecordClear(const GpuPaths& paths) {
    std::error_code error;
    std::filesystem::remove(gpuOffRecordPath(paths), error);
    if (error && error != std::errc::no_such_file_or_directory)
        return std::unexpected(Error::Io);
    return {};
}

std::expected<void, Error> gpuOffRecordClearViaHelper(const GpuPaths& paths) {
    return callHelper(
        paths, std::array<std::string, 1>{"gpu-off-clear"}, false, "clear the gpu off record");
}

namespace {

bool runtimePmSupported(const GpuDevice& device) {
    return device.vendor == GpuVendor::Amd || device.runtimeD3;
}

std::expected<GpuOffMethod, Error> resolveMethod(const Config& config, const GpuDevice& device) {
    if (config.gpuOffMethod == "none")
        return GpuOffMethod::None;
    if (config.gpuOffMethod == "runtime-pm") {
        if (runtimePmSupported(device))
            return GpuOffMethod::RuntimePm;
        return std::unexpected(Error::Unsupported);
    }
    if (config.gpuOffMethod == "acpi") {
        if (device.vendor == GpuVendor::Amd)
            return std::unexpected(Error::Unsupported);
        if (!acpiPathValid(device.acpiPath))
            return std::unexpected(Error::Unsupported);
        return GpuOffMethod::Acpi;
    }
    if (runtimePmSupported(device))
        return GpuOffMethod::RuntimePm;
    return GpuOffMethod::None;
}

std::string_view offUnavailableReason(const Config& config, const GpuDevice& device) {
    if (config.gpuOffMethod == "none")
        return "method-none";
    if (config.gpuOffMethod == "acpi" && device.vendor == GpuVendor::Amd)
        return "acpi-unsupported";
    if (config.gpuOffMethod == "acpi" && !acpiPathValid(device.acpiPath))
        return "no-acpi-path";
    if (config.gpuOffMethod == "runtime-pm")
        return "no-pr3";
    return "method-none";
}

bool driverBound(const GpuDevice& device) {
    return std::ranges::any_of(device.functions, [](const auto& function) {
        std::error_code error;
        const auto target = std::filesystem::read_symlink(function / "driver", error);
        return !error && !target.empty();
    });
}

}

std::expected<GpuOffMethod, Error> gpuResolveMethod(const GpuPaths& paths, const Config& config) {
    if (config.gpuOffMethod == "none")
        return GpuOffMethod::None;
    const auto detected = gpuDetect(paths);
    if (!detected)
        return std::unexpected(detected.error());
    if (detected->vendor == GpuVendor::None)
        return std::unexpected(Error::Unsupported);
    return resolveMethod(config, *detected);
}

GpuReadiness gpuReadiness(const GpuPaths& paths,
                          const Config& config,
                          const GpuDevice& device,
                          std::span<const pid_t> busy) {
    GpuReadiness readiness;
    const auto method = resolveMethod(config, device);
    if (method)
        readiness.method = *method;
    if (gpuStuckModule(paths)) {
        readiness.reason = "stuck";
        return readiness;
    }
    if (!method) {
        readiness.reason = offUnavailableReason(config, device);
        return readiness;
    }
    if (readiness.method == GpuOffMethod::None) {
        readiness.reason = "method-none";
        return readiness;
    }
    if (!busy.empty()) {
        readiness.reason = "busy";
        return readiness;
    }
    if (driverBound(device) && readiness.method == GpuOffMethod::Acpi) {
        readiness.reason = "driver-bound";
        return readiness;
    }
    readiness.safeToOff = true;
    return readiness;
}

std::string_view gpuVendorName(GpuVendor vendor) {
    if (vendor == GpuVendor::Nvidia)
        return "nvidia";
    if (vendor == GpuVendor::Amd)
        return "amd";
    return "none";
}

std::string_view gpuMethodName(GpuOffMethod method) {
    switch (method) {
    case GpuOffMethod::RuntimePm:
        return "runtime-pm";
    case GpuOffMethod::Acpi:
        return "acpi";
    case GpuOffMethod::None:
        return "none";
    }
    return "none";
}

std::string_view gpuPowerStateName(GpuPowerState state) {
    switch (state) {
    case GpuPowerState::D0:
        return "D0";
    case GpuPowerState::D1:
        return "D1";
    case GpuPowerState::D2:
        return "D2";
    case GpuPowerState::D3hot:
        return "D3hot";
    case GpuPowerState::D3cold:
        return "D3cold";
    case GpuPowerState::Unknown:
        return "Unknown";
    }
    return "Unknown";
}

std::vector<std::string> gpuDrmNodes(const GpuDevice& device) {
    std::vector<std::string> nodes;
    if (!device.cardNode.empty())
        nodes.push_back(device.cardNode);
    if (!device.renderNode.empty())
        nodes.push_back(device.renderNode);
    return nodes;
}

GpuPaths gpuPathsDefault() {
    GpuPaths paths;
    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    std::filesystem::path base;
    if (runtime != nullptr && *runtime != '\0') {
        base = std::filesystem::path{runtime};
    } else {
        const char* home = std::getenv("HOME");
        if (home != nullptr && *home != '\0') {
            base = std::filesystem::path{home} / ".cache" / "laptop-powerctl";
        } else {
            std::error_code tempError;
            auto temp = std::filesystem::temp_directory_path(tempError);
            if (tempError)
                temp = std::filesystem::path{"/tmp"};
            base = temp / ("laptop-powerctl-" + std::to_string(getuid()));
        }
    }
    paths.pinPath = base / "laptop-powerctl-gpu.pin";
    if (const char* devRoot = std::getenv("LAPTOP_POWERCTL_DEV_ROOT");
        devRoot != nullptr && *devRoot != '\0')
        paths.devRoot = devRoot;
    if (const char* procRoot = std::getenv("LAPTOP_POWERCTL_PROC_ROOT");
        procRoot != nullptr && *procRoot != '\0')
        paths.procRoot = procRoot;
    if (const char* runDir = std::getenv("LAPTOP_POWERCTL_RUN_DIR");
        runDir != nullptr && *runDir != '\0')
        paths.runDir = runDir;
    return paths;
}

std::optional<ModuleStatus> moduleStatus(const std::filesystem::path& procRoot,
                                         std::string_view name) {
    const auto text = readSysfs(procRoot, "modules");
    if (!text)
        return std::nullopt;
    std::size_t offset{0};
    while (offset < text->size()) {
        const auto end = text->find('\n', offset);
        const auto length = end == std::string::npos ? text->size() - offset : end - offset;
        const auto fields = spaceSeparated(std::string_view{*text}.substr(offset, length));
        offset = end == std::string::npos ? text->size() : end + 1;
        if (fields.size() < 5 || fields[0] != name)
            continue;
        long refCount{};
        const auto [pointer, error] =
            std::from_chars(fields[2].data(), fields[2].data() + fields[2].size(), refCount);
        if (error != std::errc{} || pointer != fields[2].data() + fields[2].size())
            return std::nullopt;
        std::string state{fields[4]};
        if (refCount < 0 && state == "Live")
            state = "Unloading";
        return ModuleStatus{.state = std::move(state), .refCount = refCount};
    }
    return std::nullopt;
}

bool moduleStuck(const ModuleStatus& status) {
    return status.state != "Live" || status.refCount < 0;
}

std::optional<StuckModule> gpuStuckModule(const GpuPaths& paths) {
    for (const auto& name : unloadOrder()) {
        const auto status = moduleStatus(paths.procRoot, name);
        if (!status || !moduleStuck(*status))
            continue;
        return StuckModule{.name = name, .state = status->state};
    }
    return std::nullopt;
}

GpuState gpuStateOf(const GpuPaths& paths) {
    if (sysfsExists(paths.sysfsRoot, "module/nvidia_drm"))
        return GpuState::Loaded;
    if (sysfsExists(paths.sysfsRoot, "module/nvidia") ||
        sysfsExists(paths.sysfsRoot, "module/nvidia_modeset") ||
        sysfsExists(paths.sysfsRoot, "module/nvidia_uvm"))
        return GpuState::Partial;
    if (sysfsExists(paths.sysfsRoot, "module"))
        return GpuState::Unloaded;
    return GpuState::Unknown;
}

std::string_view gpuStateName(GpuState state) {
    switch (state) {
    case GpuState::Loaded:
        return "loaded";
    case GpuState::Partial:
        return "partial";
    case GpuState::Unloaded:
        return "unloaded";
    case GpuState::Unknown:
        return "unknown";
    }
    return "unknown";
}

namespace {

std::optional<double> hwmonWatts(const std::filesystem::path& directory) {
    for (const auto* name : {"power1_average", "power1_input"}) {
        const auto text = readSysfs(directory, name);
        if (!text)
            continue;
        const auto field = trimSpaces(*text);
        double value{};
        const auto [pointer, error] =
            std::from_chars(field.data(), field.data() + field.size(), value);
        if (error != std::errc{} || pointer != field.data() + field.size() || !std::isfinite(value))
            continue;
        return value / 1'000'000.0;
    }
    return std::nullopt;
}

}

GpuDraw gpuDrawOf(const GpuPaths& paths) {
    GpuDraw draw;
    const auto detected = gpuDetect(paths);
    if (!detected || detected->vendor == GpuVendor::None)
        return draw;
    if (detected->vendor == GpuVendor::Nvidia) {
        draw.moduleLoaded = sysfsExists(paths.sysfsRoot, "module/nvidia") ||
                            sysfsExists(paths.sysfsRoot, "module/nvidia_drm");
        if (!draw.moduleLoaded)
            return draw;
        const std::array<std::string, 3> command{
            paths.nvidiaSmiPath.string(),
            "--query-gpu=power.draw",
            "--format=csv,noheader,nounits",
        };
        const auto captured = runCaptured(command, DRAW_TIMEOUT);
        if (!captured || captured->status != 0)
            return draw;
        const auto text = trimSpaces(captured->text);
        double watts{};
        const auto [pointer, error] =
            std::from_chars(text.data(), text.data() + text.size(), watts);
        if (error != std::errc{} || pointer != text.data() + text.size() || !std::isfinite(watts))
            return draw;
        draw.watts = watts;
        return draw;
    }
    draw.moduleLoaded = driverBound(*detected);
    if (!draw.moduleLoaded)
        return draw;
    std::error_code error;
    std::filesystem::directory_iterator iterator{detected->pciPath / "hwmon", error};
    if (error)
        return draw;
    for (const auto& entry : iterator) {
        if (!entry.path().filename().string().starts_with("hwmon"))
            continue;
        if (const auto watts = hwmonWatts(entry.path())) {
            draw.watts = watts;
            break;
        }
    }
    return draw;
}

std::string pidListText(const std::vector<pid_t>& pids) {
    std::string text;
    for (const auto pid : pids) {
        if (!text.empty())
            text += ' ';
        text += std::to_string(pid);
    }
    return text;
}

std::string gpuPowerText(const GpuDraw& draw, GpuPowerState state) {
    if (draw.moduleLoaded)
        return draw.watts ? std::format("{:.1f} W", *draw.watts) : "unknown";
    return state == GpuPowerState::D3cold ? "off" : "unknown";
}

std::expected<std::vector<pid_t>, Error> gpuBusyPids(const GpuPaths& paths) {
    const auto device = gpuDetect(paths);
    if (!device) {
        if (device.error() == Error::NotFound)
            return std::vector<pid_t>{};
        return std::unexpected(device.error());
    }
    auto numbers = drmDeviceNumbers(paths, *device);
    if (!numbers)
        return std::unexpected(numbers.error());
    nvidiaDeviceNumbers(paths, *numbers);
    std::error_code error;
    std::filesystem::directory_iterator iterator{paths.procRoot, error};
    if (error)
        return std::unexpected(Error::Io);
    std::vector<pid_t> busy;
    for (const auto& entry : iterator) {
        const auto name = entry.path().filename().string();
        if (!isNumeric(name))
            continue;
        int value{};
        const auto [pointer, parseError] =
            std::from_chars(name.data(), name.data() + name.size(), value);
        if (parseError != std::errc{} || pointer != name.data() + name.size())
            continue;
        if (pidHoldsGpuDevice(entry.path() / "fd", *numbers))
            busy.push_back(static_cast<pid_t>(value));
    }
    return busy;
}

namespace {

int openPinFile(const std::filesystem::path& path, int flags) {
    const int openFlags =
        static_cast<int>(static_cast<unsigned>(flags) | static_cast<unsigned>(O_NOFOLLOW) |
                         static_cast<unsigned>(O_CLOEXEC));
    return ::open(path.c_str(), openFlags, 0600);
}

std::string readPin(int descriptor) {
    std::string text;
    std::array<char, 128> buffer{};
    const ssize_t length = pread(descriptor, buffer.data(), buffer.size(), 0);
    if (length <= 0)
        return text;
    text.assign(buffer.data(), static_cast<std::size_t>(length));
    while (!text.empty() && std::string_view{" \t\r\n"}.contains(text.back()))
        text.pop_back();
    return text;
}

std::optional<pid_t> livePinPid(std::string_view text) {
    if (text.empty())
        return std::nullopt;
    int value{};
    const auto [pointer, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || pointer != text.data() + text.size() || value <= 0)
        return std::nullopt;
    errno = 0;
    if (kill(static_cast<pid_t>(value), 0) == 0 || errno == EPERM)
        return static_cast<pid_t>(value);
    return std::nullopt;
}

bool writePin(int descriptor, std::string_view content) {
    if (ftruncate(descriptor, 0) != 0)
        return false;
    std::string data{content};
    data += '\n';
    std::size_t offset{0};
    while (offset < data.size()) {
        const ssize_t written = pwrite(
            descriptor, data.data() + offset, data.size() - offset, static_cast<off_t>(offset));
        if (written < 0) {
            if (errno == EINTR)
                continue;
            return false;
        }
        offset += static_cast<std::size_t>(written);
    }
    return true;
}

std::expected<void, Error> removePinFile(const std::filesystem::path& path) {
    std::error_code error;
    std::filesystem::remove(path, error);
    if (error && error != std::errc::no_such_file_or_directory)
        return std::unexpected(Error::Io);
    return {};
}

std::expected<void, Error>
closePin(int descriptor, const std::filesystem::path& path, std::string_view expected) {
    std::expected<void, Error> result;
    if (readPin(descriptor) == expected)
        result = removePinFile(path);
    close(descriptor);
    return result;
}

bool ensurePinDirectory(const std::filesystem::path& path) {
    const auto parent = path.parent_path();
    if (parent.empty())
        return true;
    std::error_code error;
    if (!std::filesystem::exists(parent, error)) {
        std::filesystem::create_directories(parent.parent_path(), error);
        if (error)
            return false;
        if (::mkdir(parent.c_str(), 0700) != 0 && errno != EEXIST)
            return false;
    }
    const int descriptor = ::open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (descriptor < 0)
        return false;
    struct stat info{};
    if (::fstat(descriptor, &info) != 0 || !S_ISDIR(info.st_mode) || info.st_uid != getuid()) {
        ::close(descriptor);
        return false;
    }
    if ((info.st_mode & static_cast<mode_t>(0777)) != 0700 && ::fchmod(descriptor, 0700) != 0) {
        ::close(descriptor);
        return false;
    }
    ::close(descriptor);
    return true;
}

}

bool gpuPinned(const GpuPaths& paths) {
    const int descriptor = openPinFile(paths.pinPath, O_RDONLY);
    if (descriptor < 0)
        return false;
    if (flock(descriptor, LOCK_SH | LOCK_NB) != 0) {
        close(descriptor);
        return true;
    }
    const auto content = readPin(descriptor);
    if (content == "manual" || livePinPid(content)) {
        close(descriptor);
        return true;
    }
    const auto removed = removePinFile(paths.pinPath);
    if (!removed)
        logWarn("cannot remove the stale gpu pin file");
    close(descriptor);
    return false;
}

std::expected<void, Error> gpuPinWrite(const GpuPaths& paths, bool pinned) {
    if (!ensurePinDirectory(paths.pinPath))
        return std::unexpected(Error::Io);
    const int descriptor = openPinFile(paths.pinPath, pinned ? (O_RDWR | O_CREAT) : O_RDWR);
    if (descriptor < 0) {
        if (!pinned && errno == ENOENT)
            return {};
        return std::unexpected(Error::Io);
    }
    if (flock(descriptor, LOCK_EX | LOCK_NB) != 0) {
        close(descriptor);
        return std::unexpected(Error::Busy);
    }
    const auto content = readPin(descriptor);
    if (livePinPid(content)) {
        close(descriptor);
        return std::unexpected(Error::Busy);
    }
    if (!pinned) {
        const auto removed = removePinFile(paths.pinPath);
        close(descriptor);
        return removed;
    }
    if (content == "manual") {
        close(descriptor);
        return {};
    }
    const bool written = writePin(descriptor, "manual");
    close(descriptor);
    return written ? std::expected<void, Error>{} : std::unexpected(Error::Io);
}

namespace {

std::string pinWarning(const GpuPaths& paths) {
    const int descriptor = openPinFile(paths.pinPath, O_RDONLY);
    if (descriptor < 0)
        return "dGPU is pinned";
    const auto content = readPin(descriptor);
    close(descriptor);
    if (content == "manual")
        return std::format("dGPU is pinned; release it with \"{} gpu pin off\"", programName());
    return "dGPU is pinned by a running \"gpu run\" command; it is released when that command "
           "exits";
}

std::expected<void, Error> waitForGpuCold(const GpuPaths& paths) {
    const auto deadline = std::chrono::steady_clock::now() + POWER_TIMEOUT;
    while (true) {
        const auto after = gpuDetect(paths);
        if (!after) {
            if (after.error() == Error::NotFound)
                return {};
            return std::unexpected(after.error());
        }
        if (after->power == GpuPowerState::D3cold)
            return {};
        const auto powerState = readSysfs(after->pciPath, "power_state");
        if (!powerState) {
            if (powerState.error() == Error::NotFound)
                return {};
            return std::unexpected(powerState.error());
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            logWarn("cannot power off the dGPU: still in {}", gpuPowerStateName(after->power));
            return std::unexpected(Error::Unsupported);
        }
        std::this_thread::sleep_for(POWER_POLL);
    }
}

std::expected<void, Error>
gpuUnloadImpl(const GpuPaths& paths, const Config& config, bool dryRun, bool ignorePin) {
    const auto detected = gpuDetect(paths);
    if (!detected) {
        if (detected.error() == Error::NotFound)
            return {};
        return std::unexpected(detected.error());
    }
    if (!ignorePin && gpuPinned(paths)) {
        logWarn("{}", pinWarning(paths));
        return std::unexpected(Error::Busy);
    }
    const GpuDevice& device = *detected;
    if (device.vendor == GpuVendor::None)
        return std::unexpected(Error::Unsupported);
    const auto method = resolveMethod(config, device);
    if (!method || *method == GpuOffMethod::None) {
        logWarn("cannot power off the dGPU: {}", offUnavailableReason(config, device));
        return std::unexpected(Error::Unsupported);
    }
    const auto busy = gpuBusyPids(paths);
    if (!busy)
        return std::unexpected(busy.error());
    if (!busy->empty()) {
        logWarn("dGPU is busy, pids: {}", pidListText(*busy));
        return std::unexpected(Error::Busy);
    }
    if (*method == GpuOffMethod::Acpi)
        return callHelper(
            paths, std::array<std::string, 1>{"gpu-off"}, dryRun, "power off the dGPU (acpi)");
    const auto called = callHelper(paths,
                                   std::array<std::string, 2>{"gpu-pm", "auto"},
                                   dryRun,
                                   "power off the dGPU (runtime-pm)");
    if (!called || dryRun)
        return called;
    return waitForGpuCold(paths);
}

std::expected<void, Error>
gpuUnloadModulesImpl(const GpuPaths& paths, bool dryRun, bool ignorePin) {
    const auto detected = gpuDetect(paths);
    if (!detected) {
        if (detected.error() == Error::NotFound)
            return {};
        return std::unexpected(detected.error());
    }
    if (detected->vendor == GpuVendor::Amd)
        return {};
    if (!ignorePin && gpuPinned(paths)) {
        logWarn("{}", pinWarning(paths));
        return std::unexpected(Error::Busy);
    }
    const GpuDevice& device = *detected;
    if (device.vendor == GpuVendor::None)
        return std::unexpected(Error::Unsupported);
    if (device.vendor == GpuVendor::Nvidia && gpuStateOf(paths) == GpuState::Unloaded)
        return {};
    const auto busy = gpuBusyPids(paths);
    if (!busy)
        return std::unexpected(busy.error());
    if (!busy->empty()) {
        logWarn("dGPU is busy, pids: {}", pidListText(*busy));
        return std::unexpected(Error::Busy);
    }
    return callHelper(
        paths, std::array<std::string, 1>{"gpu-unload"}, dryRun, "unload the dGPU modules");
}

}

std::expected<void, Error> gpuUnload(const GpuPaths& paths, const Config& config, bool dryRun) {
    return gpuUnloadImpl(paths, config, dryRun, false);
}

std::expected<void, Error> gpuLoad(const GpuPaths& paths, const Config& config, bool dryRun) {
    const auto detected = gpuDetect(paths);
    if (!detected) {
        if (detected.error() == Error::NotFound)
            return {};
        return std::unexpected(detected.error());
    }
    const GpuDevice& device = *detected;
    if (device.vendor == GpuVendor::None)
        return std::unexpected(Error::Unsupported);
    const auto method = resolveMethod(config, device);
    if (!method) {
        logWarn("cannot power on the dGPU: {}", offUnavailableReason(config, device));
        return std::unexpected(Error::Unsupported);
    }
    if (*method == GpuOffMethod::Acpi)
        return callHelper(
            paths, std::array<std::string, 1>{"gpu-on"}, dryRun, "power on the dGPU (acpi)");
    if (*method == GpuOffMethod::RuntimePm)
        return callHelper(paths,
                          std::array<std::string, 2>{"gpu-pm", "on"},
                          dryRun,
                          "power on the dGPU (runtime-pm)");
    logWarn("cannot power on the dGPU: method-none");
    return std::unexpected(Error::Unsupported);
}

std::expected<void, Error> gpuUnloadModules(const GpuPaths& paths, bool dryRun) {
    return gpuUnloadModulesImpl(paths, dryRun, false);
}

std::expected<void, Error> gpuLoadModules(const GpuPaths& paths, bool dryRun) {
    const auto detected = gpuDetect(paths);
    if (!detected) {
        if (detected.error() == Error::NotFound)
            return {};
        return std::unexpected(detected.error());
    }
    if (detected->vendor == GpuVendor::None)
        return std::unexpected(Error::Unsupported);
    if (detected->vendor == GpuVendor::Amd)
        return {};
    return callHelper(
        paths, std::array<std::string, 1>{"gpu-load"}, dryRun, "load the dGPU modules");
}

std::expected<int, Error>
gpuRun(const GpuPaths& paths, const Config& config, std::span<const std::string> command) {
    if (command.empty())
        return std::unexpected(Error::Usage);
    const auto detected = gpuDetect(paths);
    if (!detected) {
        if (detected.error() == Error::NotFound)
            return runCommandStatus(command);
        return std::unexpected(detected.error());
    }
    if (const auto busy = gpuBusyPids(paths); busy && !busy->empty())
        logWarn("the dGPU is already held by pids {}; it may stay powered after the command",
                pidListText(*busy));
    const std::string owner = std::to_string(getpid());
    if (!ensurePinDirectory(paths.pinPath)) {
        logError("cannot create the gpu pin directory");
        return std::unexpected(Error::Io);
    }
    const int descriptor = openPinFile(paths.pinPath, O_RDWR | O_CREAT);
    if (descriptor < 0) {
        logError("cannot open the gpu pin file");
        return std::unexpected(Error::Io);
    }
    if (flock(descriptor, LOCK_EX | LOCK_NB) != 0) {
        close(descriptor);
        logError("another gpu-run session is already active");
        return std::unexpected(Error::Busy);
    }
    const auto content = readPin(descriptor);
    if (content == "manual" || livePinPid(content)) {
        close(descriptor);
        logError("another gpu-run session is already active");
        return std::unexpected(Error::Busy);
    }
    if (!writePin(descriptor, owner)) {
        close(descriptor);
        return std::unexpected(Error::Io);
    }

    const auto method = gpuResolveMethod(paths, config);
    const bool powered = method.has_value() && *method != GpuOffMethod::None;
    const auto loaded = powered ? gpuLoad(paths, config, false) : gpuLoadModules(paths, false);
    if (!loaded) {
        const auto closed = closePin(descriptor, paths.pinPath, owner);
        if (!closed)
            logWarn("cannot remove the gpu pin file");
        return std::unexpected(loaded.error());
    }
    struct sigaction forward{};
    forward.sa_handler = forwardSignal;
    sigemptyset(&forward.sa_mask);
    forward.sa_flags = 0;
    struct sigaction previousInt{};
    struct sigaction previousTerm{};
    sigaction(SIGINT, &forward, &previousInt);
    sigaction(SIGTERM, &forward, &previousTerm);
    const auto status =
        runCommandStatus(command, std::chrono::milliseconds{0}, recordChild, clearChild);
    sigaction(SIGINT, &previousInt, nullptr);
    sigaction(SIGTERM, &previousTerm, nullptr);
    const auto unloaded = powered ? gpuUnloadImpl(paths, config, false, true)
                                  : gpuUnloadModulesImpl(paths, false, true);
    if (!unloaded)
        logWarn("dGPU cleanup failed: {}", describe(unloaded.error()));
    const auto closed = closePin(descriptor, paths.pinPath, owner);
    if (!closed)
        logWarn("cannot remove the gpu pin file");
    if (!status)
        return std::unexpected(status.error());
    return *status;
}

}
