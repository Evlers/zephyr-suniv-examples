# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(reel_diagnostics)

target_include_directories(app PRIVATE include)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/app_watchdog.cmake)

target_sources(app PRIVATE
    src/main.c
    src/reel_backend.c
    src/reel_cli.c
    src/reel_display.c
    src/reel_touch.c
    src/gt911_strap.c
    src/reel_audio.c
    src/reel_storage.c
    src/reel_bus.c
    src/reel_pmic.c
    src/reel_power_rails.c
    src/reel_usb.c
)

if(CONFIG_REEL_DIAGNOSTICS_UI)
    target_include_directories(app PRIVATE ui)
    include(ui/sources.cmake)
    target_sources(app PRIVATE
        src/reel_ui_zephyr.c
        src/reel_ui_snapshot.c
        src/reel_ui_actions.c
        ${REEL_UI_SOURCES}
    )
endif()

if(CONFIG_UDC_MUSB_SUNIV)
    target_sources(app PRIVATE src/reel_usb_device.c)
endif()

if(CONFIG_USBD_MSC_CLASS)
    target_sources(app PRIVATE src/reel_usb_storage.c)
endif()
