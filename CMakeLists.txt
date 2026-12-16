cmake_minimum_required(VERSION 3.25)
project(laptop-powerctl VERSION 0.9.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CTest)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(LAPTOP_POWERCTL_WERROR "Treat compiler warnings as errors" OFF)
add_compile_options(-Wall -Wextra -Wpedantic)
if(LAPTOP_POWERCTL_WERROR)
    add_compile_options(-Werror)
endif()

set(LAPTOP_POWERCTL_SYSCONFDIR "/etc" CACHE PATH "Directory for the system configuration")

configure_file(
    include/laptop-powerctl/version.hpp.in
    ${CMAKE_BINARY_DIR}/generated/laptop-powerctl/version.hpp
    @ONLY
)

string(TIMESTAMP LAPTOP_POWERCTL_MAN_DATE "%Y-%m-%d" UTC)
configure_file(
    man/laptop-powerctl.1.in
    ${CMAKE_BINARY_DIR}/man/laptop-powerctl.1
    @ONLY
)

add_library(laptop-powerctl_core STATIC
    src/error.cpp
    src/config.cpp
    src/sysfs.cpp
    src/exec.cpp
    src/log.cpp
    src/json.cpp
    src/hook.cpp
    src/notify.cpp
    src/acpi.cpp
    src/gpu.cpp
    src/pm.cpp
    src/completion.cpp
    src/color.cpp
    src/power.cpp
    src/watch.cpp
    src/status.cpp
    src/brightness.cpp
    src/charge.cpp
)

target_include_directories(laptop-powerctl_core PUBLIC include ${CMAKE_BINARY_DIR}/generated)

add_executable(laptop-powerctl
    src/main.cpp
    src/cli/parse.cpp
    src/cli/dispatch.cpp
    src/cli/help.cpp
    src/cli/common.cpp
    src/cli/policy.cpp
    src/cli/gpu.cpp
    src/cli/charge.cpp
    src/cli/config.cpp
    src/cli/hook.cpp
    src/cli/watch.cpp
)
target_link_libraries(laptop-powerctl PRIVATE laptop-powerctl_core)

add_library(laptop-powerctl_helper_core STATIC
    src/error.cpp
    src/sysfs.cpp
    src/exec.cpp
    src/log.cpp
    src/acpi.cpp
    src/gpu.cpp
    src/pm.cpp
    src/color.cpp
    src/brightness.cpp
    src/charge.cpp
)
target_include_directories(laptop-powerctl_helper_core PUBLIC include)
target_compile_options(laptop-powerctl_helper_core PRIVATE -fno-exceptions -fno-rtti)

add_executable(laptop-powerctl-helper src/helper_main.cpp)
target_link_libraries(laptop-powerctl-helper PRIVATE laptop-powerctl_helper_core)
target_compile_options(laptop-powerctl-helper PRIVATE -fno-exceptions -fno-rtti)

foreach(target laptop-powerctl_core laptop-powerctl_helper_core)
    target_compile_options(${target} PRIVATE -fstack-protector-strong)
endforeach()
foreach(target laptop-powerctl laptop-powerctl-helper)
    target_compile_options(${target} PRIVATE -fstack-protector-strong)
    target_link_options(${target} PRIVATE -Wl,-z,relro -Wl,-z,now)
endforeach()
set(LAPTOP_POWERCTL_COMPLETION_DIR "${CMAKE_BINARY_DIR}/completions")
add_custom_command(
    OUTPUT
        "${LAPTOP_POWERCTL_COMPLETION_DIR}/_laptop-powerctl"
        "${LAPTOP_POWERCTL_COMPLETION_DIR}/laptop-powerctl.bash"
        "${LAPTOP_POWERCTL_COMPLETION_DIR}/laptop-powerctl.fish"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${LAPTOP_POWERCTL_COMPLETION_DIR}"
    COMMAND sh -c "\"$<TARGET_FILE:laptop-powerctl>\" completion zsh > \"${LAPTOP_POWERCTL_COMPLETION_DIR}/_laptop-powerctl\""
    COMMAND sh -c "\"$<TARGET_FILE:laptop-powerctl>\" completion bash > \"${LAPTOP_POWERCTL_COMPLETION_DIR}/laptop-powerctl.bash\""
    COMMAND sh -c "\"$<TARGET_FILE:laptop-powerctl>\" completion fish > \"${LAPTOP_POWERCTL_COMPLETION_DIR}/laptop-powerctl.fish\""
    DEPENDS laptop-powerctl
    VERBATIM
)
add_custom_target(laptop-powerctl-completions ALL
    DEPENDS
        "${LAPTOP_POWERCTL_COMPLETION_DIR}/_laptop-powerctl"
        "${LAPTOP_POWERCTL_COMPLETION_DIR}/laptop-powerctl.bash"
        "${LAPTOP_POWERCTL_COMPLETION_DIR}/laptop-powerctl.fish"
)

if(BUILD_TESTING)
    find_package(Catch2 3 REQUIRED)
    include(Catch)

    set(LAPTOP_POWERCTL_TESTS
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
        test_brightness
        test_charge
    )

    foreach(test_name IN LISTS LAPTOP_POWERCTL_TESTS)
        add_executable(${test_name} tests/${test_name}.cpp)
        target_link_libraries(${test_name} PRIVATE laptop-powerctl_core Catch2::Catch2WithMain)
        target_compile_definitions(${test_name} PRIVATE
            LAPTOP_POWERCTL_BINARY="${CMAKE_BINARY_DIR}/laptop-powerctl"
        )
        if(test_name STREQUAL "test_cli")
            target_compile_definitions(${test_name} PRIVATE
                LAPTOP_POWERCTL_MAN_PAGE="${CMAKE_BINARY_DIR}/man/laptop-powerctl.1"
            )
        endif()
        if(test_name STREQUAL "test_helper")
            target_compile_definitions(${test_name} PRIVATE
                LAPTOP_POWERCTL_HELPER_BINARY="${CMAKE_BINARY_DIR}/laptop-powerctl-helper"
            )
        endif()
        catch_discover_tests(${test_name} WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            PROPERTIES SKIP_RETURN_CODE 4)
    endforeach()

    add_test(NAME install_staging
        COMMAND sh "${CMAKE_SOURCE_DIR}/tests/test_install.sh" "${CMAKE_BINARY_DIR}")
endif()

install(TARGETS laptop-powerctl RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS laptop-powerctl-helper RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(CODE "
    set(CMAKE_INSTALL_FULL_BINDIR \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}\")
    set(LAPTOP_POWERCTL_HELPER \"\${CMAKE_INSTALL_FULL_BINDIR}/laptop-powerctl-helper\")
    set(PROJECT_VERSION \"${PROJECT_VERSION}\")
    set(LAPTOP_POWERCTL_MAN_DATE \"${LAPTOP_POWERCTL_MAN_DATE}\")
    set(stage_prefix \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}\")
    set(man_dir \"\${stage_prefix}/${CMAKE_INSTALL_MANDIR}/man1\")
    set(init_dir \"\$ENV{DESTDIR}${LAPTOP_POWERCTL_SYSCONFDIR}/init.d\")
    set(systemd_dir \"\${stage_prefix}/lib/systemd/system\")
    set(udev_dir \"\${stage_prefix}/lib/udev/rules.d\")
    file(MAKE_DIRECTORY \"\${man_dir}\" \"\${init_dir}\" \"\${systemd_dir}\" \"\${udev_dir}\")
    configure_file(\"${CMAKE_CURRENT_SOURCE_DIR}/man/laptop-powerctl.1.in\"
        \"\${man_dir}/laptop-powerctl.1\" @ONLY)
    configure_file(\"${CMAKE_CURRENT_SOURCE_DIR}/etc/init.d/laptop-powerctl-boot.in\"
        \"\${init_dir}/laptop-powerctl-boot\" @ONLY)
    file(CHMOD \"\${init_dir}/laptop-powerctl-boot\"
        PERMISSIONS
            OWNER_READ OWNER_WRITE OWNER_EXECUTE
            GROUP_READ GROUP_EXECUTE
            WORLD_READ WORLD_EXECUTE)
    configure_file(\"${CMAKE_CURRENT_SOURCE_DIR}/etc/systemd/system/laptop-powerctl-boot.service.in\"
        \"\${systemd_dir}/laptop-powerctl-boot.service\" @ONLY)
    configure_file(\"${CMAKE_CURRENT_SOURCE_DIR}/etc/udev/rules.d/90-laptop-powerctl-usb.rules.in\"
        \"\${udev_dir}/90-laptop-powerctl-usb.rules\" @ONLY)
    list(APPEND CMAKE_INSTALL_MANIFEST_FILES
        \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_MANDIR}/man1/laptop-powerctl.1\"
        \"${LAPTOP_POWERCTL_SYSCONFDIR}/init.d/laptop-powerctl-boot\"
        \"\${CMAKE_INSTALL_PREFIX}/lib/systemd/system/laptop-powerctl-boot.service\"
        \"\${CMAKE_INSTALL_PREFIX}/lib/udev/rules.d/90-laptop-powerctl-usb.rules\"
        \"${LAPTOP_POWERCTL_SYSCONFDIR}/laptop-powerctl.conf\")
")
install(FILES "${LAPTOP_POWERCTL_COMPLETION_DIR}/_laptop-powerctl"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/zsh/site-functions)
install(FILES "${LAPTOP_POWERCTL_COMPLETION_DIR}/laptop-powerctl.bash"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/bash-completion/completions
        RENAME laptop-powerctl)
install(FILES "${LAPTOP_POWERCTL_COMPLETION_DIR}/laptop-powerctl.fish"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/fish/vendor_completions.d
        RENAME laptop-powerctl.fish)
install(FILES LICENSE README.md CHANGELOG.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(FILES contrib/display-niri.sh
        DESTINATION ${CMAKE_INSTALL_DATADIR}/laptop-powerctl/examples
        PERMISSIONS
            OWNER_READ OWNER_WRITE OWNER_EXECUTE
            GROUP_READ GROUP_EXECUTE
            WORLD_READ WORLD_EXECUTE)

install(CODE "
    file(REMOVE \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/lpctl\")
    file(CREATE_LINK laptop-powerctl
        \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/lpctl\"
        SYMBOLIC)
    file(REMOVE \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_DATADIR}/bash-completion/completions/lpctl\")
    file(CREATE_LINK laptop-powerctl
        \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_DATADIR}/bash-completion/completions/lpctl\"
        SYMBOLIC)
")

install(CODE "
    set(config_dir \"${LAPTOP_POWERCTL_SYSCONFDIR}\")
    set(config_file \"\$ENV{DESTDIR}\${config_dir}/laptop-powerctl.conf\")
    if(NOT EXISTS \"\${config_file}\")
        file(INSTALL DESTINATION \"\${config_dir}\" TYPE FILE
            FILES \"${CMAKE_CURRENT_SOURCE_DIR}/etc/laptop-powerctl.conf\"
            RENAME laptop-powerctl.conf)
    else()
        message(STATUS \"Keeping existing \${config_file}\")
    endif()
")
