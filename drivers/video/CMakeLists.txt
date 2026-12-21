# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(suniv_video_driver_test)

target_include_directories(app PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../common
	${CMAKE_CURRENT_SOURCE_DIR}/../../common/media
	${CMAKE_CURRENT_SOURCE_DIR}/../../common/video)

set(ve_asset_dir "${CMAKE_CURRENT_BINARY_DIR}/generated/ve")
set(ve_generator "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_ve_assets.py")
set(jpeg_images
	"${ve_asset_dir}/jpeg_images.c"
	"${ve_asset_dir}/jpeg_images.h"
)
set(mjpeg_streams
	"${ve_asset_dir}/mjpeg_streams.c"
	"${ve_asset_dir}/mjpeg_streams.h"
)

add_custom_command(
	OUTPUT ${jpeg_images} ${mjpeg_streams}
	COMMAND "${PYTHON_EXECUTABLE}" "${ve_generator}" --out-dir "${ve_asset_dir}"
	DEPENDS "${ve_generator}"
	COMMENT "Generating VE JPEG images and MJPEG streams"
	VERBATIM
)

target_include_directories(app PRIVATE
	"${CMAKE_CURRENT_SOURCE_DIR}/src"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/common"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/ve"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/jpeg"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/mjpeg"
	"${ve_asset_dir}"
)
target_sources(app PRIVATE
	src/main.c
	src/common/video_common.c
	src/ve/ve_cmds.c
	../../common/media/media_volume.c
	../../common/media/media_usb_msc.c
	../../common/video/ve_usb.c
	src/jpeg/jpeg_cmds.c
	src/jpeg/jpeg_wb.c
	src/mjpeg/mjpeg_player.c
	src/mjpeg/mjpeg_reader.c
	src/mjpeg/mjpeg_cmds.c
	${jpeg_images}
	${mjpeg_streams}
)

if(CONFIG_FILE_SYSTEM)
	target_sources(app PRIVATE ../../common/video/video_file.c src/mjpeg/mjpeg_prefetch.c)
endif()

if(CONFIG_VIDEO_MP4_PLAYER)
	target_sources(app PRIVATE
		src/player/mp4_cmds.c
		src/player/mp4_player.c
		../../common/video/mp4_reader.c
		src/player/mp4_video.c
	)
endif()
