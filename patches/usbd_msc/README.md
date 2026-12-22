# USB MSC INQUIRY and endpoint shutdown

[简体中文](README.zh-CN.md) | English

Local patch for Zephyr v4.5.0. No upstream submission.

The SCSI INQUIRY response contains fixed-width vendor, product and
revision fields. GCC diagnoses a `strncpy` bound equal to the full
destination width when optimizing for speed. The response is already
zero-initialized. Copy at most the field width with `strnlen` and
`memcpy` to preserve padding and all characters of a full-width value.

Used with `drivers/usb_msc` speed-optimized builds (warnings as errors).

## Endpoint shutdown

Patch 0002 releases cancelled transfers without queuing a new command
on a disabled endpoint. Zephyr can deliver those completions before the
class disable callback. If a new configuration arrives first, the worker
drains the previous configuration's buffers before queuing the next
command block wrapper. A host Bulk-Only reset keeps its active endpoints.

The patch applies to the Zephyr v4.5.0 MSC class, including the USB device
mode of the media examples. It has not been submitted upstream.
