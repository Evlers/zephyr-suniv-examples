/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * USB MSC device backend for the shared media volume manager.
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>

#include "media_volume_internal.h"

#if !MEDIA_USB_DEVICE
/* Keep the translation unit non-empty in builds without USB MSC device. */
typedef int media_usb_msc_translation_unit_t;
#else

#include <zephyr/drivers/disk.h>
#include <zephyr/storage/disk_access.h>
#include <zephyr/usb/class/usbd_msc.h>
#include <zephyr/usb/usbd.h>
#if defined(CONFIG_SHELL)
#include <zephyr/shell/shell.h>
#endif

struct media_export_disk {
	struct disk_info disk;
	enum media_volume_id id;
};

static struct media_export_disk export_disks[] = {
#if MEDIA_HAS_SD
	{
		.disk = {.name = "MSD0"},
		.id = MEDIA_VOLUME_SD,
	},
#endif
#if MEDIA_HAS_DDR
	{
		.disk = {.name = "MSD1"},
		.id = MEDIA_VOLUME_DDR,
	},
#endif
};

static K_MUTEX_DEFINE(usb_control_lock);
static atomic_t usb_device_enabled;
static atomic_t usb_host_attached;
static atomic_t usb_disabling;

static struct media_export_disk *media_export_disk(struct disk_info *disk)
{
	return CONTAINER_OF(disk, struct media_export_disk, disk);
}

static int media_export_init(struct disk_info *disk)
{
	ARG_UNUSED(disk);
	return 0;
}

static int media_export_status(struct disk_info *disk)
{
	return media_volume_export_status(media_export_disk(disk)->id);
}

static int media_export_read(struct disk_info *disk, uint8_t *data_buf, uint32_t start_sector,
			     uint32_t num_sector)
{
	return media_volume_export_read(media_export_disk(disk)->id, data_buf, start_sector,
					num_sector);
}

static int media_export_write(struct disk_info *disk, const uint8_t *data_buf,
			      uint32_t start_sector, uint32_t num_sector)
{
	return media_volume_export_write(media_export_disk(disk)->id, data_buf, start_sector,
					 num_sector);
}

static int media_export_ioctl(struct disk_info *disk, uint8_t cmd, void *buff)
{
	if (cmd == DISK_IOCTL_CTRL_INIT || cmd == DISK_IOCTL_CTRL_DEINIT) {
		return 0;
	}
	return media_volume_export_ioctl(media_export_disk(disk)->id, cmd, buff);
}

static const struct disk_operations media_export_ops = {
	.init = media_export_init,
	.status = media_export_status,
	.read = media_export_read,
	.write = media_export_write,
	.erase = NULL,
	.ioctl = media_export_ioctl,
};

USBD_DEVICE_DEFINE(media_usbd, DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)), 0x2fe3, 0x0002);
USBD_DESC_LANG_DEFINE(media_lang);
USBD_DESC_MANUFACTURER_DEFINE(media_mfr, "Evlers");
USBD_DESC_PRODUCT_DEFINE(media_product, "Suniv Media Storage");
USBD_DESC_CONFIG_DEFINE(media_fs_cfg_desc, "Full Speed");
USBD_DESC_CONFIG_DEFINE(media_hs_cfg_desc, "High Speed");
USBD_CONFIGURATION_DEFINE(media_fs_config, 0, 100, &media_fs_cfg_desc);
USBD_CONFIGURATION_DEFINE(media_hs_config, 0, 100, &media_hs_cfg_desc);

#if MEDIA_HAS_SD
USBD_DEFINE_MSC_LUN(lun0_sd, "MSD0", "Evlers", "Suniv Media SD", "1.00");
#endif
#if MEDIA_HAS_DDR
USBD_DEFINE_MSC_LUN(lun1_ddr, "MSD1", "Evlers", "Suniv Media DDR", "1.00");
#endif

bool media_usb_msc_active(void)
{
	return atomic_get(&usb_device_enabled) != 0 && atomic_get(&usb_host_attached) != 0;
}

static void media_usb_msg_cb(struct usbd_context *ctx, const struct usbd_msg *msg)
{
	ARG_UNUSED(ctx);

	if (atomic_get(&usb_disabling) != 0) {
		return;
	}
	if (msg->type == USBD_MSG_CONFIGURATION) {
		bool attached = msg->status != 0 && atomic_get(&usb_device_enabled) != 0;

		if (attached != (atomic_get(&usb_host_attached) != 0)) {
			atomic_set(&usb_host_attached, attached ? 1 : 0);
			media_volume_notify();
		}
	} else if (msg->type == USBD_MSG_RESET || msg->type == USBD_MSG_VBUS_REMOVED) {
		if (atomic_cas(&usb_host_attached, 1, 0)) {
			media_volume_notify();
		}
	}
}

int media_usb_msc_init(void)
{
	int ret;

	for (size_t i = 0; i < ARRAY_SIZE(export_disks); i++) {
		export_disks[i].disk.ops = &media_export_ops;
		ret = disk_access_register(&export_disks[i].disk);
		if (ret != 0) {
			printk("media: cannot register %s export disk: %d\n",
			       export_disks[i].disk.name, ret);
			return ret;
		}
	}

	ret = usbd_add_descriptor(&media_usbd, &media_lang);
	if (ret != 0) {
		return ret;
	}
	ret = usbd_add_descriptor(&media_usbd, &media_mfr);
	if (ret != 0) {
		return ret;
	}
	ret = usbd_add_descriptor(&media_usbd, &media_product);
	if (ret != 0) {
		return ret;
	}

	if (USBD_SUPPORTS_HIGH_SPEED &&
	    usbd_caps_speed(&media_usbd) == USBD_SPEED_HS) {
		ret = usbd_add_configuration(&media_usbd, USBD_SPEED_HS,
					     &media_hs_config);
		if (ret != 0) {
			return ret;
		}
		ret = usbd_register_all_classes(&media_usbd, USBD_SPEED_HS, 1, NULL);
		if (ret != 0) {
			return ret;
		}
		ret = usbd_device_set_code_triple(&media_usbd, USBD_SPEED_HS, 0, 0, 0);
		if (ret != 0) {
			return ret;
		}
	}

	ret = usbd_add_configuration(&media_usbd, USBD_SPEED_FS,
				     &media_fs_config);
	if (ret != 0) {
		return ret;
	}
	ret = usbd_register_all_classes(&media_usbd, USBD_SPEED_FS, 1, NULL);
	if (ret != 0) {
		return ret;
	}
	ret = usbd_device_set_code_triple(&media_usbd, USBD_SPEED_FS, 0, 0, 0);
	if (ret != 0) {
		return ret;
	}
	ret = usbd_msg_register_cb(&media_usbd, media_usb_msg_cb);
	if (ret != 0) {
		return ret;
	}
	ret = usbd_init(&media_usbd);
	if (ret != 0) {
		return ret;
	}

	atomic_set(&usb_device_enabled, 1);
	ret = usbd_enable(&media_usbd);
	if (ret != 0) {
		atomic_clear(&usb_device_enabled);
	}
	return ret;
}

#if defined(CONFIG_SHELL)
static const char *media_export_mount_point(enum media_volume_id id)
{
	switch (id) {
	case MEDIA_VOLUME_SD:
		return "/SD:";
	case MEDIA_VOLUME_DDR:
		return "/DDR:";
	default:
		return "?";
	}
}

static int cmd_usb_msc_on(const struct shell *sh, size_t argc, char **argv)
{
	int ret;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	k_mutex_lock(&usb_control_lock, K_FOREVER);
	if (atomic_get(&usb_device_enabled) != 0) {
		k_mutex_unlock(&usb_control_lock);
		shell_print(sh, "usb_msc: already enabled");
		return 0;
	}
	atomic_set(&usb_device_enabled, 1);
	ret = usbd_enable(&media_usbd);
	if (ret == -EALREADY) {
		ret = 0;
	}
	if (ret != 0) {
		atomic_clear(&usb_device_enabled);
		if (atomic_cas(&usb_host_attached, 1, 0)) {
			media_volume_notify();
		}
	}
	k_mutex_unlock(&usb_control_lock);

	if (ret != 0) {
		shell_error(sh, "usb_msc: enable failed: %d", ret);
	} else {
		shell_print(sh, "usb_msc: enabled");
	}
	return ret;
}

static int cmd_usb_msc_off(const struct shell *sh, size_t argc, char **argv)
{
	int ret;
	bool done = false;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	k_mutex_lock(&usb_control_lock, K_FOREVER);
	if (atomic_get(&usb_device_enabled) == 0) {
		k_mutex_unlock(&usb_control_lock);
		shell_print(sh, "usb_msc: already disabled");
		return 0;
	}
	atomic_set(&usb_disabling, 1);
	ret = usbd_disable(&media_usbd);
	if (ret == -EALREADY) {
		ret = 0;
	}
	if (ret != 0) {
		atomic_clear(&usb_disabling);
		k_mutex_unlock(&usb_control_lock);
		shell_error(sh, "usb_msc: disable failed: %d", ret);
		return ret;
	}
	atomic_clear(&usb_device_enabled);
	atomic_clear(&usb_host_attached);
	atomic_clear(&usb_disabling);
	media_volume_notify();

	for (int i = 0; i < 200; i++) {
		if (!media_volume_any_exported()) {
			done = true;
			break;
		}
		k_msleep(10);
	}
	k_mutex_unlock(&usb_control_lock);

	if (!done) {
		shell_error(sh, "usb_msc: disable timed out; volume still exported");
		return -ETIMEDOUT;
	}
	shell_print(sh, "usb_msc: disabled; local volumes remounted");
	return 0;
}

static int cmd_usb_msc_status(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	shell_print(sh, "usb_msc: %s, host %s",
		    atomic_get(&usb_device_enabled) != 0 ? "enabled" : "disabled",
		    atomic_get(&usb_host_attached) != 0 ? "attached" : "detached");
	for (size_t i = 0; i < ARRAY_SIZE(export_disks); i++) {
		struct media_export_disk *d = &export_disks[i];
		bool mounted;
		bool exported;
		bool ready;
		bool read_only;
		const char *state;

		media_volume_get_status(d->id, &mounted, &exported, &ready, &read_only);
		if (exported && ready) {
			state = "exported";
		} else if (exported) {
			state = "export pending";
		} else {
			state = mounted ? "mounted" : "unmounted";
		}
		shell_print(sh, "  %s %s, %s", media_export_mount_point(d->id), state,
			    read_only ? "ro" : "rw");
	}
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(
	usb_msc_cmds,
	SHELL_CMD(on, NULL, "Enable USB MSC device sharing", cmd_usb_msc_on),
	SHELL_CMD(off, NULL, "Disable sharing and remount volumes locally",
		  cmd_usb_msc_off),
	SHELL_CMD(status, NULL, "Show USB MSC sharing and volume state",
		  cmd_usb_msc_status),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(usb_msc, &usb_msc_cmds, "USB MSC device sharing", NULL);
#endif /* CONFIG_SHELL */

#endif /* MEDIA_USB_DEVICE */
