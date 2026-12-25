# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(suniv_audio_app)

add_subdirectory(../../common/media media)

target_include_directories(app PRIVATE ../../common/audio)

target_include_directories(app PRIVATE src)

target_sources(app PRIVATE
	src/main.c
	src/shell.c
	src/player.c
	src/source.c
	src/pcm_output.c
	src/formats/wav.c
	src/formats/mp3.c
)
