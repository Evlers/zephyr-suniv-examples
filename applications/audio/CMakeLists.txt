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
	src/input.c
)
target_sources_ifdef(CONFIG_AUDIO_PLAYER_OGG app PRIVATE src/formats/ogg.c)
target_sources_ifdef(CONFIG_FLAC_DECODER app PRIVATE src/formats/flac.c)
target_sources_ifdef(CONFIG_MP3_DECODER app PRIVATE src/formats/mp3.c)
target_sources_ifdef(CONFIG_AUDIO_PLAYER_AAC app PRIVATE src/formats/aac.c)
target_sources_ifdef(CONFIG_AUDIO_PLAYER_ADTS app PRIVATE src/formats/adts.c)
if(CONFIG_AUDIO_PLAYER_M4A)
	target_include_directories(app PRIVATE ../../common/video)
	target_sources(app PRIVATE src/formats/m4a.c)
endif()
