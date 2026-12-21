# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(suniv_audio_app)

target_include_directories(app PRIVATE ../../common/media)

target_sources(app PRIVATE
	src/main.c
	src/wav.c
	../../common/media/media_volume.c
	../../common/media/media_usb_msc.c
)

# Optional DDR FAT bench image: a FAT16 image built from the WAV files in
# AUDIO_DDR_FAT_DIR is linked into .rodata and copied into the DDR ramdisk
# region declared by boards/ddr_fat.overlay at boot.
if(AUDIO_DDR_FAT_DIR)
	set(ddr_fat_gen "${CMAKE_CURRENT_BINARY_DIR}/generated/ddr_fat")
	file(MAKE_DIRECTORY "${ddr_fat_gen}")
	file(GLOB ddr_fat_wavs CONFIGURE_DEPENDS "${AUDIO_DDR_FAT_DIR}/*.wav")
	if(NOT ddr_fat_wavs)
		message(FATAL_ERROR "AUDIO_DDR_FAT_DIR has no .wav files: ${AUDIO_DDR_FAT_DIR}")
	endif()
	if(NOT AUDIO_DDR_FAT_SIZE_MB)
		set(AUDIO_DDR_FAT_SIZE_MB 8)
	endif()
	set(ddr_fat_bin "${ddr_fat_gen}/ddr_fat.bin")
	set(ddr_fat_asm "${ddr_fat_gen}/ddr_fat_image.S")
	add_custom_command(
		OUTPUT ${ddr_fat_bin} ${ddr_fat_asm}
		COMMAND ${PYTHON_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_fat16_image.py
			--out ${ddr_fat_bin} --asm ${ddr_fat_asm}
			--symbol ddr_fat_image --size-mb ${AUDIO_DDR_FAT_SIZE_MB}
			${ddr_fat_wavs}
		DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_fat16_image.py ${ddr_fat_wavs}
		COMMENT "Generating DDR FAT image (${AUDIO_DDR_FAT_SIZE_MB} MiB)"
		VERBATIM
	)
	set_source_files_properties(${ddr_fat_asm} PROPERTIES
		OBJECT_DEPENDS "${ddr_fat_bin}"
		LANGUAGE ASM)
	target_sources(app PRIVATE ${ddr_fat_asm})
endif()
