/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Persistent FAT volume mounts with hot-plug remounting.  USB MSC device
 * sharing is implemented in media_usb_msc.c on top of the export interface.
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/iterable_sections.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#if defined(CONFIG_SHELL)
#include <zephyr/shell/shell.h>
#endif

#include "media_volume_internal.h"

#if MEDIA_HAS_FATFS
#include <ff.h>
#include <zephyr/fs/fs.h>
#include <zephyr/storage/disk_access.h>
#if MEDIA_HAS_USB
#include <zephyr/usb/class/usbh_msc.h>
#endif
#if MEDIA_HAS_SD
#include <zephyr/drivers/sdhc.h>
#include <zephyr/sd/sd_spec.h>
#endif
#endif

#if MEDIA_HAS_SD
#define MEDIA_SD_NODE DT_ALIAS(sdhc0)
#if DT_NODE_HAS_PROP(MEDIA_SD_NODE, cd_gpios) || DT_NODE_HAS_PROP(MEDIA_SD_NODE, non_removable)
#define MEDIA_SD_HAS_DETECT 1
#else
#define MEDIA_SD_HAS_DETECT 0
#endif
#endif

#define MEDIA_POLL_MS       500
#define MEDIA_RETRY_MIN_MS  1000
#define MEDIA_RETRY_MAX_MS  2000
#define MEDIA_IDENTITY_SIZE 16U
#define MEDIA_SECTOR_SIZE   512U

#if MEDIA_ACTIVE

struct media_volume {
	const char *disk;
	const char *mount_point;
	enum media_volume_id id;
	struct k_mutex lock;
	FATFS fatfs;
	struct fs_mount_t mount;
	bool mounted;
	bool stale;
	bool read_only;
	uint32_t active;
	uint32_t media_id;
	uint8_t identity[MEDIA_IDENTITY_SIZE];
	bool identity_valid;
	int64_t next_try_ms;
	uint32_t backoff_ms;
#if MEDIA_USB_DEVICE
	bool exported;
	bool export_ready;
	bool export_ref;
#endif
};

static struct media_volume volumes[] = {
#if MEDIA_HAS_SD
	{
		.disk = "SD",
		.mount_point = "/SD:",
		.id = MEDIA_VOLUME_SD,
	},
#endif
#if MEDIA_HAS_USB
	{
		.disk = "USB",
		.mount_point = "/USB:",
		.id = MEDIA_VOLUME_USB,
	},
#endif
#if MEDIA_HAS_DDR
	{
		.disk = "DDR",
		.mount_point = "/DDR:",
		.id = MEDIA_VOLUME_DDR,
	},
#endif
};

static K_MUTEX_DEFINE(init_lock);
static struct k_sem media_wake;
static K_THREAD_STACK_DEFINE(media_stack, 4096);
static struct k_thread media_thread;
static bool initialized;

#if defined(CONFIG_SHELL)
/*
 * Zephyr's shell marks a handler as active in shell_ctx for its whole
 * execution. The fs shell keeps files and directories open inside one
 * command, so unmounting or exporting a volume during an fs command can
 * leave those handles stale. Defer automatic media transitions until the
 * fs command finishes; other shell commands do not hold filesystem handles.
 */
static bool volume_manager_shell_busy(void)
{
	STRUCT_SECTION_FOREACH(shell, sh) {
		const char *cmd;

		if (sh->ctx == NULL || !sh->ctx->ctx.flags.cmd_ctx) {
			continue;
		}
		cmd = sh->ctx->cmd_buff;
		while (*cmd == ' ' || *cmd == '\t') {
			cmd++;
		}
		if (strncmp(cmd, "fs", 2U) == 0 &&
		    (cmd[2] == '\0' || cmd[2] == ' ' || cmd[2] == '\t')) {
			return true;
		}
	}

	return false;
}
#else
static bool volume_manager_shell_busy(void)
{
	return false;
}
#endif

void media_volume_notify(void)
{
#if MEDIA_ACTIVE
	k_sem_give(&media_wake);
#endif
}

#if MEDIA_HAS_SD
/* Shared probe buffer, serialized by the SD volume lock. */
static uint8_t sd_probe[MEDIA_SECTOR_SIZE] __aligned(32);
#endif

#if MEDIA_HAS_SD && !MEDIA_SD_HAS_DETECT
/*
 * Slots without a card-detect GPIO: issue CMD0 then CMD55 at 400 kHz to
 * check whether a card answers before attempting a full FatFs mount. This
 * avoids long, noisy failed mounts while the slot is empty.
 */
static bool sd_slot_probe(void)
{
	const struct device *host = DEVICE_DT_GET(MEDIA_SD_NODE);
	struct sdhc_io io;
	struct sdhc_command cmd;
	int ret;

	if (!device_is_ready(host)) {
		return false;
	}
	memset(&io, 0, sizeof(io));
	io.clock = SDMMC_CLOCK_400KHZ;
	io.bus_mode = SDHC_BUSMODE_PUSHPULL;
	io.power_mode = SDHC_POWER_ON;
	io.bus_width = SDHC_BUS_WIDTH1BIT;
	io.timing = SDHC_TIMING_LEGACY;
	io.signal_voltage = SD_VOL_3_3_V;
	if (sdhc_set_io(host, &io) != 0) {
		return false;
	}
	k_busy_wait(1000);

	memset(&cmd, 0, sizeof(cmd));
	cmd.opcode = SD_GO_IDLE_STATE;
	cmd.response_type = SD_RSP_TYPE_NONE;
	cmd.timeout_ms = 100;
	if (sdhc_request(host, &cmd, NULL) != 0) {
		return false;
	}
	k_busy_wait(1000);

	memset(&cmd, 0, sizeof(cmd));
	cmd.opcode = SD_APP_CMD;
	cmd.response_type = SD_RSP_TYPE_R1;
	cmd.timeout_ms = 100;
	ret = sdhc_request(host, &cmd, NULL);
	return ret == 0;
}
#endif

#if MEDIA_USB_DEVICE
static bool volume_is_exportable(const struct media_volume *v)
{
#if MEDIA_HAS_SD
	if (v->id == MEDIA_VOLUME_SD) {
		return true;
	}
#endif
#if MEDIA_HAS_DDR
	if (v->id == MEDIA_VOLUME_DDR) {
		return true;
	}
#endif
	return false;
}
#endif

static struct media_volume *volume_by_id(enum media_volume_id id)
{
	for (size_t i = 0; i < ARRAY_SIZE(volumes); i++) {
		if (volumes[i].id == id) {
			return &volumes[i];
		}
	}
	return NULL;
}

static struct media_volume *volume_for_path(const char *path)
{
	for (size_t i = 0; i < ARRAY_SIZE(volumes); i++) {
		struct media_volume *v = &volumes[i];
		size_t len = strlen(v->mount_point);

		if (strncmp(path, v->mount_point, len) == 0 &&
		    (path[len] == '\0' || path[len] == '/')) {
			return v;
		}
	}
	return NULL;
}

static bool path_uses_known_volume(const char *path)
{
	static const char *const prefixes[] = {
		"/SD:",
		"/USB:",
		"/DDR:",
	};

	for (size_t i = 0; i < ARRAY_SIZE(prefixes); i++) {
		size_t len = strlen(prefixes[i]);

		if (strncmp(path, prefixes[i], len) == 0 &&
		    (path[len] == '\0' || path[len] == '/')) {
			return true;
		}
	}
	return false;
}

static int volume_unmount_locked(struct media_volume *v)
{
	int ret;

	if (!v->mounted) {
		v->stale = false;
		return 0;
	}

	ret = fs_unmount(&v->mount);
	if (ret == 0 || ret == -EINVAL) {
		v->mounted = false;
		v->stale = false;
		ret = 0;
	}
	return ret;
}

#if MEDIA_HAS_USB
int media_volume_usb_set_enabled(bool enable)
{
	struct media_volume *v = volume_by_id(MEDIA_VOLUME_USB);
	int ret = 0;

	/* Exclude the mount worker and new opens through the whole transition.
	 * The USB bus thread never takes the volume lock.
	 */
	k_mutex_lock(&v->lock, K_FOREVER);
	if (!enable) {
		if (v->active != 0U || (v->mounted && volume_manager_shell_busy())) {
			ret = -EBUSY;
		} else {
			ret = volume_unmount_locked(v);
		}
	}
	if (ret == 0) {
		ret = media_usb_host_set_enabled(enable);
		v->next_try_ms = 0;
	}
	k_mutex_unlock(&v->lock);
	media_volume_notify();
	return ret;
}

int media_volume_acquire_usb_disk(void)
{
	struct media_volume *v = volume_by_id(MEDIA_VOLUME_USB);
	int ret = media_volume_init();

	if (ret != 0) {
		return ret;
	}
	k_mutex_lock(&v->lock, K_FOREVER);
	if (!media_usb_host_enabled() || !usbh_msc_ready()) {
		ret = -ENODEV;
	} else {
		v->active++;
	}
	k_mutex_unlock(&v->lock);
	return ret;
}
#endif /* MEDIA_HAS_USB */

#if MEDIA_HAS_SD
static int volume_check_sd(struct media_volume *v)
{
	int status = disk_access_status(v->disk);
	int ret;

	if ((status & DISK_STATUS_NOMEDIA) != 0) {
		return -ENODEV;
	}
	ret = disk_access_read(v->disk, sd_probe, 0U, 1U);
	if (ret != 0) {
		return ret;
	}
	if (!v->identity_valid) {
		memcpy(v->identity, sd_probe, sizeof(v->identity));
		v->identity_valid = true;
		return 0;
	}
	return memcmp(sd_probe, v->identity, sizeof(v->identity)) == 0 ? 0 : -ENODEV;
}
#endif

static int volume_check_locked(struct media_volume *v)
{
	if (!v->mounted) {
		return -ENODEV;
	}
	switch (v->id) {
#if MEDIA_HAS_SD
	case MEDIA_VOLUME_SD:
		return volume_check_sd(v);
#endif
#if MEDIA_HAS_USB
	case MEDIA_VOLUME_USB: {
		struct usbh_msc_info info;
		int ret = usbh_msc_get_info(&info);

		if (ret != 0) {
			return ret;
		}
		return info.media_id == v->media_id ? 0 : -ENODEV;
	}
#endif
	case MEDIA_VOLUME_DDR:
		return 0;
	default:
		return -EINVAL;
	}
}

static int volume_mount_locked(struct media_volume *v)
{
	int ret;

	if (v->mounted) {
		return 0;
	}

#if MEDIA_HAS_USB
	if (v->id == MEDIA_VOLUME_USB) {
		struct usbh_msc_info info;

		if (!media_usb_host_enabled()) {
			return -ENODEV;
		}
		ret = usbh_msc_get_info(&info);
		if (ret != 0) {
			return ret;
		}
		v->media_id = info.media_id;
	}
#endif

	ret = fs_mount(&v->mount);
	if (ret != 0) {
		/* FatFs registers the volume before reading its boot sector;
		 * undo the registration and the disk reference acquired by
		 * this attempt. -EBUSY means another mount owns the slot.
		 */
		if (ret != -EBUSY) {
			(void)f_mount(NULL, v->mount_point + 1, 0);
			(void)disk_access_ioctl(v->disk, DISK_IOCTL_CTRL_DEINIT, NULL);
		}
		return ret;
	}
	v->mounted = true;

#if MEDIA_HAS_USB
	if (v->id == MEDIA_VOLUME_USB) {
		struct usbh_msc_info info;

		/* The disk may have changed while fs_mount() probed it. */
		ret = usbh_msc_get_info(&info);
		if (ret != 0 || info.media_id != v->media_id) {
			(void)volume_unmount_locked(v);
			return ret != 0 ? ret : -ENODEV;
		}
		printk("media: %s mounted (read-only)\n", v->mount_point);
	}
#endif
#if MEDIA_HAS_SD
	if (v->id == MEDIA_VOLUME_SD) {
		ret = disk_access_read(v->disk, sd_probe, 0U, 1U);
		if (ret != 0) {
			(void)volume_unmount_locked(v);
			return ret;
		}
		memcpy(v->identity, sd_probe, sizeof(v->identity));
		v->identity_valid = true;
	}
#endif

	v->stale = false;
	v->backoff_ms = MEDIA_RETRY_MIN_MS;
	return 0;
}

static void volume_retry_backoff(struct media_volume *v, int64_t now)
{
	v->next_try_ms = now + v->backoff_ms;
	if (v->backoff_ms < MEDIA_RETRY_MAX_MS) {
		v->backoff_ms = MIN(v->backoff_ms * 2U, MEDIA_RETRY_MAX_MS);
	}
}

static void volume_refresh_locked(struct media_volume *v)
{
	int64_t now;
	int ret;

	if (v->mounted) {
		if (v->stale && v->active != 0U) {
			return;
		}
		ret = volume_check_locked(v);
		if (ret == 0) {
			v->stale = false;
		} else {
			v->stale = true;
			if (v->active == 0U && !volume_manager_shell_busy() &&
			    volume_unmount_locked(v) == 0) {
				v->next_try_ms = v->id == MEDIA_VOLUME_USB ?
							 0 :
							 k_uptime_get() + MEDIA_RETRY_MIN_MS;
			}
		}
		return;
	}

#if MEDIA_HAS_USB
	if (v->id == MEDIA_VOLUME_USB && (!media_usb_host_enabled() || !usbh_msc_ready())) {
		/* Cheap readiness poll; mount as soon as a disk appears. */
		v->next_try_ms = 0;
		return;
	}
#endif
#if MEDIA_HAS_SD
	if (v->id == MEDIA_VOLUME_SD) {
		if ((disk_access_status(v->disk) & DISK_STATUS_NOMEDIA) != 0) {
			v->next_try_ms = 0;
			return;
		}
#if !MEDIA_SD_HAS_DETECT
		if (!sd_slot_probe()) {
			v->next_try_ms = 0;
			return;
		}
#endif
	}
#endif

	now = k_uptime_get();

	if (now < v->next_try_ms) {
		return;
	}
	ret = volume_mount_locked(v);
	if (ret != 0) {
		volume_retry_backoff(v, now);
	}
}

#if MEDIA_USB_DEVICE
static void volume_export_stop_locked(struct media_volume *v)
{
	if (v->export_ref) {
		bool force = true;

		(void)disk_access_ioctl(v->disk, DISK_IOCTL_CTRL_SYNC, NULL);
		if (disk_access_ioctl(v->disk, DISK_IOCTL_CTRL_DEINIT, NULL) != 0) {
			(void)disk_access_ioctl(v->disk, DISK_IOCTL_CTRL_DEINIT, &force);
		}
		v->export_ref = false;
	}
	v->exported = false;
	v->export_ready = false;
#if MEDIA_HAS_SD
	v->identity_valid = false;
#endif
}

static int volume_export_check_locked(struct media_volume *v)
{
	if (!v->exported || !v->export_ready || !v->export_ref) {
		return -ENODEV;
	}
#if MEDIA_HAS_SD
	if (v->id == MEDIA_VOLUME_SD) {
		int ret;

		if (disk_access_status(v->disk) != DISK_STATUS_OK) {
			return -ENODEV;
		}
		/* Verify that the card still answers commands. Do not compare
		 * sector 0 contents: a PC may legitimately write or format the
		 * exported card while it is shared.
		 */
		ret = disk_access_read(v->disk, sd_probe, 0U, 1U);
		if (ret != 0) {
			return ret;
		}
	}
#endif
	return 0;
}

static int volume_export_start_locked(struct media_volume *v)
{
	int ret;

	if (!volume_is_exportable(v) || v->active != 0U) {
		return -EBUSY;
	}
	if (volume_manager_shell_busy()) {
		return -EBUSY;
	}
	if (v->exported || v->export_ref) {
		volume_export_stop_locked(v);
	}
	if (v->mounted) {
		ret = volume_unmount_locked(v);
		if (ret != 0) {
			return ret;
		}
	}

	ret = disk_access_init(v->disk);
	if (ret != 0) {
		v->export_ref = false;
		v->exported = false;
		v->export_ready = false;
		return ret;
	}
	v->export_ref = true;
	v->exported = true;
	v->export_ready = false;

#if MEDIA_HAS_SD
	if (v->id == MEDIA_VOLUME_SD) {
		ret = disk_access_read(v->disk, sd_probe, 0U, 1U);
		if (ret != 0) {
			volume_export_stop_locked(v);
			return ret;
		}
		memcpy(v->identity, sd_probe, sizeof(v->identity));
		v->identity_valid = true;
	}
#endif
	/* The DDR ramdisk is ready as soon as its disk reference is held. */
	v->export_ready = true;
	v->stale = false;
	v->backoff_ms = MEDIA_RETRY_MIN_MS;
	return 0;
}

static void volume_export_finish_locked(struct media_volume *v)
{
	if (!v->exported && !v->export_ref) {
		return;
	}
	volume_export_stop_locked(v);
	v->stale = false;
	v->next_try_ms = 0;
	v->backoff_ms = MEDIA_RETRY_MIN_MS;
}

static void volume_export_service_locked(struct media_volume *v)
{
	int64_t now;
	int ret;

	if (!volume_is_exportable(v) || v->active != 0U) {
		return;
	}
	if (volume_manager_shell_busy()) {
		return;
	}

	if (v->exported) {
		if (volume_export_check_locked(v) == 0) {
			v->export_ready = true;
			return;
		}
		volume_export_stop_locked(v);
		v->next_try_ms = 0;
	}

	now = k_uptime_get();
	if (now < v->next_try_ms) {
		return;
	}
	ret = volume_export_start_locked(v);
	if (ret != 0 && ret != -EBUSY) {
		volume_retry_backoff(v, now);
	}
}

/*
 * Make sure a volume is ready for a host SCSI request. Called from the USB
 * MSC thread as well as the media thread, so the first host command after
 * SET_CONFIGURATION does not race the background export preparation.
 */
static int volume_export_ensure_locked(struct media_volume *v)
{
	int64_t now;
	int ret;

	if (!volume_is_exportable(v) || v->active != 0U) {
		return -EBUSY;
	}
	if (volume_manager_shell_busy()) {
		return -EBUSY;
	}
	if (v->exported && v->export_ready && v->export_ref) {
		return 0;
	}
	if (v->exported) {
		ret = volume_export_check_locked(v);
		if (ret == 0) {
			v->export_ready = true;
			return 0;
		}
		volume_export_stop_locked(v);
		v->next_try_ms = 0;
	}

	now = k_uptime_get();
	if (now < v->next_try_ms) {
		return -ENODEV;
	}
	ret = volume_export_start_locked(v);
	if (ret != 0) {
		if (ret != -EBUSY) {
			volume_retry_backoff(v, now);
		}
		return ret;
	}
	return 0;
}

static struct media_volume *volume_export_lookup(enum media_volume_id id)
{
	struct media_volume *v = volume_by_id(id);

	if (v == NULL || !volume_is_exportable(v)) {
		return NULL;
	}
	return v;
}

int media_volume_export_status(enum media_volume_id id)
{
	struct media_volume *v = volume_export_lookup(id);
	int ret;

	if (v == NULL) {
		return DISK_STATUS_NOMEDIA;
	}

	k_mutex_lock(&v->lock, K_FOREVER);
	if (!media_usb_msc_active()) {
		k_mutex_unlock(&v->lock);
		return DISK_STATUS_NOMEDIA;
	}
	ret = volume_export_ensure_locked(v);
	if (ret != 0) {
		k_mutex_unlock(&v->lock);
		return DISK_STATUS_NOMEDIA;
	}
	ret = disk_access_status(v->disk);
	if (ret != DISK_STATUS_OK) {
		v->export_ready = false;
		media_volume_notify();
		ret = DISK_STATUS_NOMEDIA;
	}
	k_mutex_unlock(&v->lock);
	return ret;
}

int media_volume_export_read(enum media_volume_id id, uint8_t *data_buf, uint32_t start_sector,
			     uint32_t num_sector)
{
	struct media_volume *v = volume_export_lookup(id);
	int ret;

	if (v == NULL) {
		return -ENODEV;
	}

	k_mutex_lock(&v->lock, K_FOREVER);
	if (!media_usb_msc_active()) {
		k_mutex_unlock(&v->lock);
		return -ENODEV;
	}
	ret = volume_export_ensure_locked(v);
	if (ret != 0) {
		k_mutex_unlock(&v->lock);
		return ret;
	}
	ret = disk_access_read(v->disk, data_buf, start_sector, num_sector);
	if (ret != 0) {
		v->export_ready = false;
		media_volume_notify();
	}
	k_mutex_unlock(&v->lock);
	return ret;
}

int media_volume_export_write(enum media_volume_id id, const uint8_t *data_buf,
			      uint32_t start_sector, uint32_t num_sector)
{
	struct media_volume *v = volume_export_lookup(id);
	int ret;

	if (v == NULL) {
		return -ENODEV;
	}

	k_mutex_lock(&v->lock, K_FOREVER);
	if (!media_usb_msc_active()) {
		k_mutex_unlock(&v->lock);
		return -ENODEV;
	}
	ret = volume_export_ensure_locked(v);
	if (ret != 0) {
		k_mutex_unlock(&v->lock);
		return ret;
	}
	ret = disk_access_write(v->disk, data_buf, start_sector, num_sector);
	if (ret != 0) {
		v->export_ready = false;
		media_volume_notify();
	}
	k_mutex_unlock(&v->lock);
	return ret;
}

int media_volume_export_ioctl(enum media_volume_id id, uint8_t cmd, void *buff)
{
	struct media_volume *v = volume_export_lookup(id);
	int ret;

	if (v == NULL) {
		return -ENODEV;
	}
	if (cmd == DISK_IOCTL_CTRL_INIT || cmd == DISK_IOCTL_CTRL_DEINIT) {
		return 0;
	}

	k_mutex_lock(&v->lock, K_FOREVER);
	if (!media_usb_msc_active()) {
		k_mutex_unlock(&v->lock);
		return -ENODEV;
	}
	ret = volume_export_ensure_locked(v);
	if (ret == 0) {
		ret = disk_access_ioctl(v->disk, cmd, buff);
	}
	k_mutex_unlock(&v->lock);
	return ret;
}

bool media_volume_any_exported(void)
{
	for (size_t i = 0; i < ARRAY_SIZE(volumes); i++) {
		struct media_volume *v = &volumes[i];
		bool exported;

		if (!volume_is_exportable(v)) {
			continue;
		}
		k_mutex_lock(&v->lock, K_FOREVER);
		exported = v->exported || v->export_ref;
		k_mutex_unlock(&v->lock);
		if (exported) {
			return true;
		}
	}
	return false;
}

void media_volume_get_status(enum media_volume_id id, bool *mounted, bool *exported,
			     bool *ready, bool *read_only)
{
	struct media_volume *v = volume_by_id(id);

	if (v == NULL) {
		*mounted = false;
		*exported = false;
		*ready = false;
		*read_only = false;
		return;
	}
	k_mutex_lock(&v->lock, K_FOREVER);
	*mounted = v->mounted;
	*exported = v->exported;
	*ready = v->export_ready;
	*read_only = v->read_only;
	k_mutex_unlock(&v->lock);
}
#endif /* MEDIA_USB_DEVICE */

static void media_thread_fn(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	for (;;) {
		if (!volume_manager_shell_busy()) {
			for (size_t i = 0; i < ARRAY_SIZE(volumes); i++) {
				struct media_volume *v = &volumes[i];

				k_mutex_lock(&v->lock, K_FOREVER);
#if MEDIA_USB_DEVICE
				if (volume_is_exportable(v)) {
					if (media_usb_msc_active()) {
						volume_export_service_locked(v);
						k_mutex_unlock(&v->lock);
						continue;
					}
					if (v->exported || v->export_ref) {
						volume_export_finish_locked(v);
					}
				}
#endif
				volume_refresh_locked(v);
				k_mutex_unlock(&v->lock);
			}
		}
		(void)k_sem_take(&media_wake, K_MSEC(MEDIA_POLL_MS));
	}
}

int media_volume_init(void)
{
#if MEDIA_USB_DEVICE
	int ret;
#endif

	k_mutex_lock(&init_lock, K_FOREVER);
	if (initialized) {
		k_mutex_unlock(&init_lock);
		return 0;
	}
	k_sem_init(&media_wake, 0, 1);
	for (size_t i = 0; i < ARRAY_SIZE(volumes); i++) {
		struct media_volume *v = &volumes[i];

		k_mutex_init(&v->lock);
		v->read_only = v->id == MEDIA_VOLUME_USB ||
			       IS_ENABLED(CONFIG_USBH_MSC_DISK);
		v->mount.type = FS_FATFS;
		v->mount.mnt_point = v->mount_point;
		v->mount.fs_data = &v->fatfs;
		v->mount.flags = FS_MOUNT_FLAG_NO_FORMAT |
				 (v->read_only ? FS_MOUNT_FLAG_READ_ONLY : 0U);
		v->backoff_ms = MEDIA_RETRY_MIN_MS;
	}
#if MEDIA_HAS_USB
	media_usb_host_init();
#endif
	k_thread_create(&media_thread, media_stack,
			K_THREAD_STACK_SIZEOF(media_stack), media_thread_fn,
			NULL, NULL, NULL, 8, 0, K_NO_WAIT);
	(void)k_thread_name_set(&media_thread, "media");
#if MEDIA_USB_DEVICE
	ret = media_usb_msc_init();
	if (ret != 0) {
		printk("media: USB MSC device init failed: %d\n", ret);
	}
#endif
	initialized = true;
	k_mutex_unlock(&init_lock);
	return 0;
}

int media_volume_acquire(const char *path, enum media_volume_id *id)
{
	struct media_volume *v;
	int ret;

	if (path == NULL || id == NULL) {
		return -EINVAL;
	}
	ret = media_volume_init();
	if (ret != 0) {
		return ret;
	}
	v = volume_for_path(path);
	if (v == NULL) {
		return path_uses_known_volume(path) ? -ENOTSUP : -EINVAL;
	}

	k_mutex_lock(&v->lock, K_FOREVER);
#if MEDIA_USB_DEVICE
	if (volume_is_exportable(v) &&
	    (media_usb_msc_active() || v->exported || v->export_ref)) {
		k_mutex_unlock(&v->lock);
		return -EBUSY;
	}
#endif
	if (v->mounted) {
		ret = volume_check_locked(v);
		if (ret != 0) {
			v->stale = true;
			if (v->active != 0U || volume_manager_shell_busy()) {
				k_mutex_unlock(&v->lock);
				return ret;
			}
			ret = volume_unmount_locked(v);
			if (ret != 0) {
				k_mutex_unlock(&v->lock);
				return ret;
			}
		} else {
			v->stale = false;
		}
	}
	if (!v->mounted) {
		if (volume_manager_shell_busy()) {
			k_mutex_unlock(&v->lock);
			return -EBUSY;
		}
		ret = volume_mount_locked(v);
		if (ret != 0) {
			volume_retry_backoff(v, k_uptime_get());
			k_mutex_unlock(&v->lock);
			return ret;
		}
	}
	v->active++;
	*id = v->id;
	k_mutex_unlock(&v->lock);
	return 0;
}

void media_volume_release(enum media_volume_id id)
{
	struct media_volume *v;
	bool wake;

	if (id == MEDIA_VOLUME_NONE) {
		return;
	}
	v = volume_by_id(id);
	if (v == NULL) {
		return;
	}
	k_mutex_lock(&v->lock, K_FOREVER);
	if (v->active != 0U) {
		v->active--;
	}
#if MEDIA_USB_DEVICE
	wake = v->active == 0U &&
	       (v->stale || (volume_is_exportable(v) && media_usb_msc_active()));
#else
	wake = v->active == 0U && v->stale;
#endif
	k_mutex_unlock(&v->lock);
	if (wake) {
		k_sem_give(&media_wake);
	}
}

#else /* MEDIA_ACTIVE */

int media_volume_init(void)
{
	return -ENOTSUP;
}

int media_volume_acquire(const char *path, enum media_volume_id *id)
{
	ARG_UNUSED(path);
	ARG_UNUSED(id);
	return -ENOTSUP;
}

void media_volume_release(enum media_volume_id id)
{
	ARG_UNUSED(id);
}

void media_volume_notify(void)
{
}

#endif /* MEDIA_ACTIVE */
