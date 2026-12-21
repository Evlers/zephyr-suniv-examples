# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(suniv_video_player)

target_include_directories(app PRIVATE
	src/audio
	src/video
	../../common/media
	../../common/video)

target_sources(app PRIVATE
	src/main.c
	src/player.c
	src/audio/audio.c
	src/audio/audio_stream.c
	src/audio/audio_output.c
	src/video/decoder.c
	src/video/display.c
	src/video/presenter.c
	../../common/video/avc_sample.c
	../../common/video/mp4_reader.c
	../../common/media/media_volume.c
	../../common/media/media_usb_msc.c
	../../common/video/video_file.c
	../../common/video/ve_usb.c
)
