cmake_minimum_required(VERSION 3.25)
project(niri-powerctl VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)
endif()

add_compile_options(-Wall -Wextra -Wpedantic -Werror)

find_package(Catch2 3 REQUIRED)
include(Catch)

add_library(niri-powerctl_core STATIC
    src/error.cpp
    src/config.cpp
    src/sysfs.cpp
    src/exec.cpp
    src/log.cpp
    src/json.cpp
    src/niri.cpp
    src/display.cpp
    src/session.cpp
    src/notify.cpp
    src/gpu.cpp
    src/pm.cpp
    src/completion.cpp
    src/color.cpp
    src/power.cpp
    src/watch.cpp
    src/status.cpp
)

configure_file(
    include/niri-powerctl/version.hpp.in
    ${CMAKE_BINARY_DIR}/generated/niri-powerctl/version.hpp
    @ONLY
)

target_include_directories(niri-powerctl_core PUBLIC include ${CMAKE_BINARY_DIR}/generated)

add_executable(niri-powerctl
    src/main.cpp
    src/cli/help.cpp
    src/cli/common.cpp
    src/cli/policy.cpp
    src/cli/display.cpp
    src/cli/session.cpp
    src/cli/gpu.cpp
    src/cli/config.cpp
    src/cli/watch.cpp
)
target_link_libraries(niri-powerctl PRIVATE niri-powerctl_core)

add_library(niri-powerctl_helper_core STATIC
    src/error.cpp
    src/sysfs.cpp
    src/exec.cpp
    src/log.cpp
    src/gpu.cpp
    src/pm.cpp
    src/completion.cpp
    src/color.cpp
)
target_include_directories(niri-powerctl_helper_core PUBLIC include)
target_compile_options(niri-powerctl_helper_core PRIVATE -fno-exceptions -fno-rtti)

add_executable(niri-powerctl-helper src/helper_main.cpp)
target_link_libraries(niri-powerctl-helper PRIVATE niri-powerctl_helper_core)
target_compile_options(niri-powerctl-helper PRIVATE -fno-exceptions -fno-rtti)

enable_testing()

set(NIRI_POWERCTL_TESTS
    test_config
    test_sysfs
    test_json
    test_exec
    test_power
    test_watch
    test_niri
    test_display
    test_session
    test_gpu
    test_pm
    test_helper
    test_cli
    test_color
    test_status
)

foreach(test_name IN LISTS NIRI_POWERCTL_TESTS)
    add_executable(${test_name} tests/${test_name}.cpp)
    target_link_libraries(${test_name} PRIVATE niri-powerctl_core Catch2::Catch2WithMain)
    target_compile_definitions(${test_name} PRIVATE NIRI_POWERCTL_BINARY="${CMAKE_BINARY_DIR}/niri-powerctl")
    catch_discover_tests(${test_name} WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endforeach()
