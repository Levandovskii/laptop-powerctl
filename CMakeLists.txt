cmake_minimum_required(VERSION 3.25)
project(niri-powerctl VERSION 0.3.1 LANGUAGES CXX)

include(GNUInstallDirs)
include(CTest)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(NIRI_POWERCTL_WERROR "Treat compiler warnings as errors" OFF)
add_compile_options(-Wall -Wextra -Wpedantic)
if(NIRI_POWERCTL_WERROR)
    add_compile_options(-Werror)
endif()

set(NIRI_POWERCTL_SYSCONFDIR "/etc" CACHE PATH "Directory for the system configuration")

configure_file(
    include/niri-powerctl/version.hpp.in
    ${CMAKE_BINARY_DIR}/generated/niri-powerctl/version.hpp
    @ONLY
)

string(TIMESTAMP NIRI_POWERCTL_MAN_DATE "%Y-%m-%d" UTC)
configure_file(
    man/niri-powerctl.1.in
    ${CMAKE_BINARY_DIR}/man/niri-powerctl.1
    @ONLY
)

add_library(niri-powerctl_core STATIC
    src/error.cpp
    src/config.cpp
    src/sysfs.cpp
    src/exec.cpp
    src/log.cpp
    src/json.cpp
    src/hook.cpp
    src/notify.cpp
    src/gpu.cpp
    src/pm.cpp
    src/completion.cpp
    src/color.cpp
    src/power.cpp
    src/watch.cpp
    src/status.cpp
)

target_include_directories(niri-powerctl_core PUBLIC include ${CMAKE_BINARY_DIR}/generated)

add_executable(niri-powerctl
    src/main.cpp
    src/cli/help.cpp
    src/cli/common.cpp
    src/cli/policy.cpp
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
    src/color.cpp
)
target_include_directories(niri-powerctl_helper_core PUBLIC include)
target_compile_options(niri-powerctl_helper_core PRIVATE -fno-exceptions -fno-rtti)

add_executable(niri-powerctl-helper src/helper_main.cpp)
target_link_libraries(niri-powerctl-helper PRIVATE niri-powerctl_helper_core)
target_compile_options(niri-powerctl-helper PRIVATE -fno-exceptions -fno-rtti)

foreach(target niri-powerctl niri-powerctl-helper)
    target_compile_options(${target} PRIVATE -fstack-protector-strong)
    target_link_options(${target} PRIVATE -Wl,-z,relro -Wl,-z,now)
endforeach()
set(NIRI_POWERCTL_COMPLETION_DIR "${CMAKE_BINARY_DIR}/completions")
add_custom_command(
    OUTPUT
        "${NIRI_POWERCTL_COMPLETION_DIR}/_niri-powerctl"
        "${NIRI_POWERCTL_COMPLETION_DIR}/niri-powerctl.bash"
        "${NIRI_POWERCTL_COMPLETION_DIR}/niri-powerctl.fish"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${NIRI_POWERCTL_COMPLETION_DIR}"
    COMMAND sh -c "\"$<TARGET_FILE:niri-powerctl>\" completion zsh > \"${NIRI_POWERCTL_COMPLETION_DIR}/_niri-powerctl\""
    COMMAND sh -c "\"$<TARGET_FILE:niri-powerctl>\" completion bash > \"${NIRI_POWERCTL_COMPLETION_DIR}/niri-powerctl.bash\""
    COMMAND sh -c "\"$<TARGET_FILE:niri-powerctl>\" completion fish > \"${NIRI_POWERCTL_COMPLETION_DIR}/niri-powerctl.fish\""
    DEPENDS niri-powerctl
    VERBATIM
)
add_custom_target(niri-powerctl-completions ALL
    DEPENDS
        "${NIRI_POWERCTL_COMPLETION_DIR}/_niri-powerctl"
        "${NIRI_POWERCTL_COMPLETION_DIR}/niri-powerctl.bash"
        "${NIRI_POWERCTL_COMPLETION_DIR}/niri-powerctl.fish"
)

if(BUILD_TESTING)
    find_package(Catch2 3 REQUIRED)
    include(Catch)

    set(NIRI_POWERCTL_TESTS
        test_config
        test_sysfs
        test_json
        test_exec
        test_power
        test_watch
        test_hook
        test_gpu
        test_pm
        test_helper
        test_cli
        test_cli_integration
        test_notify
        test_color
        test_status
    )

    foreach(test_name IN LISTS NIRI_POWERCTL_TESTS)
        add_executable(${test_name} tests/${test_name}.cpp)
        target_link_libraries(${test_name} PRIVATE niri-powerctl_core Catch2::Catch2WithMain)
        target_compile_definitions(${test_name} PRIVATE
            NIRI_POWERCTL_BINARY="${CMAKE_BINARY_DIR}/niri-powerctl"
        )
        if(test_name STREQUAL "test_cli")
            target_compile_definitions(${test_name} PRIVATE
                NIRI_POWERCTL_MAN_PAGE="${CMAKE_BINARY_DIR}/man/niri-powerctl.1"
            )
        endif()
        if(test_name STREQUAL "test_helper")
            target_compile_definitions(${test_name} PRIVATE
                NIRI_POWERCTL_HELPER_BINARY="${CMAKE_BINARY_DIR}/niri-powerctl-helper"
            )
        endif()
        catch_discover_tests(${test_name} WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    endforeach()

    add_test(NAME install_staging
        COMMAND sh "${CMAKE_SOURCE_DIR}/tests/test_install.sh" "${CMAKE_BINARY_DIR}")
endif()

install(TARGETS niri-powerctl RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS niri-powerctl-helper RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES "${CMAKE_BINARY_DIR}/man/niri-powerctl.1"
        DESTINATION ${CMAKE_INSTALL_MANDIR}/man1)
install(FILES "${NIRI_POWERCTL_COMPLETION_DIR}/_niri-powerctl"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/zsh/site-functions)
install(FILES "${NIRI_POWERCTL_COMPLETION_DIR}/niri-powerctl.bash"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/bash-completion/completions
        RENAME niri-powerctl)
install(FILES "${NIRI_POWERCTL_COMPLETION_DIR}/niri-powerctl.fish"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/fish/vendor_completions.d
        RENAME niri-powerctl.fish)
install(FILES LICENSE README.md CHANGELOG.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(FILES contrib/display-niri.sh
        DESTINATION ${CMAKE_INSTALL_DATADIR}/niri-powerctl/examples
        PERMISSIONS
            OWNER_READ OWNER_WRITE OWNER_EXECUTE
            GROUP_READ GROUP_EXECUTE
            WORLD_READ WORLD_EXECUTE)

install(CODE "
    file(REMOVE \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/npctl\")
    file(CREATE_LINK niri-powerctl
        \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/npctl\"
        SYMBOLIC)
    file(REMOVE \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_DATADIR}/bash-completion/completions/npctl\")
    file(CREATE_LINK niri-powerctl
        \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_DATADIR}/bash-completion/completions/npctl\"
        SYMBOLIC)
")

install(CODE "
    set(config_dir \"${NIRI_POWERCTL_SYSCONFDIR}\")
    set(config_file \"\$ENV{DESTDIR}\${config_dir}/niri-powerctl.conf\")
    if(NOT EXISTS \"\${config_file}\")
        file(INSTALL DESTINATION \"\${config_dir}\" TYPE FILE
            FILES \"${CMAKE_CURRENT_SOURCE_DIR}/etc/niri-powerctl.conf\"
            RENAME niri-powerctl.conf)
    else()
        message(STATUS \"Keeping existing \${config_file}\")
    endif()
")
