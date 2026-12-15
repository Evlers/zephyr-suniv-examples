# SPDX-License-Identifier: Apache-2.0
#
# Include from an example CMakeLists.txt after find_package(Zephyr) to link
# the shared watchdog keeper when CONFIG_WATCHDOG is enabled:
#
#   include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/app_watchdog.cmake)

if(CONFIG_WATCHDOG)
    target_sources(app PRIVATE ${CMAKE_CURRENT_LIST_DIR}/app_watchdog.c)
    target_sources_ifdef(CONFIG_DRIVER_SHELL_WATCHDOG app PRIVATE
                         ${CMAKE_CURRENT_LIST_DIR}/shell_watchdog.c)
    target_include_directories(app PRIVATE ${CMAKE_CURRENT_LIST_DIR})
endif()
