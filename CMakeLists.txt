cmake_minimum_required(VERSION 3.20)
project(powerctl C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)
endif()

add_compile_options(-Wall -Wextra -Wpedantic -Werror)

add_library(powerctl_core STATIC
    src/sysfs.c
    src/config.c
    src/exec.c
    src/log.c
    src/display.c
    src/notify.c
    src/gpu.c
    src/helper.c
    src/pm.c
    src/power.c
    src/status.c
)

target_include_directories(powerctl_core PUBLIC include)
target_compile_definitions(powerctl_core PUBLIC _POSIX_C_SOURCE=200809L)

add_executable(powerctl src/main.c)
target_link_libraries(powerctl PRIVATE powerctl_core)

add_executable(powerctl-helper src/helper_main.c)
target_link_libraries(powerctl-helper PRIVATE powerctl_core)

enable_testing()

set(POWERCTL_TESTS test_sysfs test_config test_power test_display test_exec test_gpu test_pm)

foreach(test_name IN LISTS POWERCTL_TESTS)
    add_executable(${test_name} tests/${test_name}.c)
    target_link_libraries(${test_name} PRIVATE powerctl_core)
    add_test(
        NAME ${test_name}
        COMMAND ${test_name}
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
endforeach()

set_tests_properties(test_exec PROPERTIES TIMEOUT 10)
