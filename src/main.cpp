#include <cstdio>
#include <exception>
#include <filesystem>
#include <string>
#include <string_view>

#include "laptop-powerctl/cli_parse.hpp"
#include "laptop-powerctl/log.hpp"

namespace {

int run(int argc, char** argv) {
    laptop_powerctl::setProgramName(std::filesystem::path{argv[0]}.filename().string());
    laptop_powerctl::cli::Invocation invocation;
    const auto parsed = laptop_powerctl::cli::parseInvocation(argc, argv, invocation);
    if (parsed.earlyCode >= 0)
        return parsed.earlyCode;
    return laptop_powerctl::cli::dispatch(invocation, argv[0]);
}

}

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& error) {
        const std::string message = std::string{"laptop-powerctl: error: "} + error.what() + "\n";
        std::fwrite(message.data(), 1, message.size(), stderr);
        return 1;
    } catch (...) {
        constexpr std::string_view message{"laptop-powerctl: error: unexpected failure\n"};
        std::fwrite(message.data(), 1, message.size(), stderr);
        return 1;
    }
}
