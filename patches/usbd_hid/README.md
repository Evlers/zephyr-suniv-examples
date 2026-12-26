# USB HID OUT cancellation

[简体中文](README.zh-CN.md) | English

For the [USB HID example](../../drivers/usb_hid/README.md) on Zephyr v4.5.0.
Follow the [patch instructions](../README.md) for `usbd_hid`.

Patch `0001` releases OUT requests cancelled with `-ECONNABORTED` without resubmitting
them to a disabled endpoint. Reception resumes on the next configuration.
