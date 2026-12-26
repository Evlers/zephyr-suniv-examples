# USB MSC INQUIRY and endpoint shutdown

[简体中文](README.zh-CN.md) | English

For USB MSC device mode on Zephyr v4.5.0, including the [RAM disk example](../../drivers/usb_msc/README.md)
and shared media. Follow the [patch instructions](../README.md) for `usbd_msc`.

- `0001` preserves full-width INQUIRY fields and zero padding, avoiding truncation warnings in speed-optimized builds.
- `0002` releases cancelled transfers during shutdown and prevents new requests on disabled endpoints.
