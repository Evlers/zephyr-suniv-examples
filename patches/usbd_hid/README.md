# USB HID OUT cancellation

[简体中文](README.zh-CN.md) | English

Local patch for Zephyr v4.5.0, used by `drivers/usb_hid`. No upstream submission.

When the stack disables an endpoint, queued OUT requests complete with
`-ECONNABORTED`. The HID class can still be marked enabled during the
completion callback. Scheduling output work at that point can submit a
buffer to a disabled endpoint.

`0001` releases the aborted buffer without scheduling more OUT work.
Successful transfers and other errors keep their existing behavior.
The next configuration primes the OUT endpoint in `usbd_hid_enable()`.
