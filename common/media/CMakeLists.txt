# SPDX-License-Identifier: Apache-2.0

target_include_directories(app PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_sources(app PRIVATE
	media_volume.c
	media_usb_msc.c
)
target_sources_ifdef(CONFIG_USBH_MSC_DISK app PRIVATE media_usb_host.c)
