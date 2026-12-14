# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(suniv_lvgl)

set(LVGL_DIR ${ZEPHYR_LVGL_MODULE_DIR})
set(LVGL_DEMOS_DIR ${LVGL_DIR}/demos)

# Include every C source of one official demo directory when its LVGL config
# symbol is enabled. CONFIG_LV_USE_DEMO_* follows the LVGL Kconfig selection;
# the exclusive CONFIG_LV_Z_DEMO_* choice only picks the entry point in main.c.
# Benchmark builds also enable CONFIG_LV_USE_DEMO_WIDGETS (its slideshow links
# the widgets demo), so the widgets sources are compiled there as well.
function(add_lvgl_demo config directory)
    if(${config})
        file(GLOB_RECURSE demo_sources CONFIGURE_DEPENDS
            "${LVGL_DEMOS_DIR}/${directory}/*.c")
        target_sources(app PRIVATE ${demo_sources})
    endif()
endfunction()

target_sources(app PRIVATE
    src/main.c
    src/lv_port_disp.c
    src/gt911_strap.c
    src/gt911_config.c
    src/plane_overlay.c
    ${LVGL_DEMOS_DIR}/lv_demos.c
)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/app_watchdog.cmake)

target_include_directories(app PRIVATE
    ${LVGL_DEMOS_DIR}/
)

add_lvgl_demo(CONFIG_LV_USE_DEMO_WIDGETS widgets)
add_lvgl_demo(CONFIG_LV_USE_DEMO_BENCHMARK benchmark)
add_lvgl_demo(CONFIG_LV_USE_DEMO_MUSIC music)
add_lvgl_demo(CONFIG_LV_USE_DEMO_KEYPAD_AND_ENCODER keypad_encoder)
