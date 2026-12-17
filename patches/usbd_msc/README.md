# USB MSC INQUIRY fields

[简体中文](README.zh-CN.md) | English

Local patch for Zephyr v4.5.0. No upstream submission.

The SCSI INQUIRY response contains fixed-width vendor, product and
revision fields. GCC diagnoses a `strncpy` bound equal to the full
destination width when optimizing for speed. The response is already
zero-initialized. Copy at most the field width with `strnlen` and
`memcpy` to preserve padding and all characters of a full-width value.

Used with `drivers/usb_msc` speed-optimized builds (warnings as errors).
