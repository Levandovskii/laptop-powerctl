cmake_minimum_required(VERSION 3.25)
project(powerctl CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)
endif()

add_compile_options(-Wall -Wextra -Wpedantic -Werror)

find_package(Catch2 3 REQUIRED)
include(Catch)

add_library(powerctl_core STATIC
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
    src/power.cpp
    src/watch.cpp
    src/status.cpp
)

target_include_directories(powerctl_core PUBLIC include)

add_executable(powerctl src/main.cpp)
target_link_libraries(powerctl PRIVATE powerctl_core)

enable_testing()

set(POWERCTL_TESTS
    test_config
    test_sysfs
    test_json
    test_exec
    test_power
    test_watch
    test_niri
    test_display
    test_session
)

foreach(test_name IN LISTS POWERCTL_TESTS)
    add_executable(${test_name} tests/${test_name}.cpp)
    target_link_libraries(${test_name} PRIVATE powerctl_core Catch2::Catch2WithMain)
    catch_discover_tests(${test_name} WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endforeach()
