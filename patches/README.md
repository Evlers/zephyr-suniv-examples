# Zephyr patch series

Patches in this directory modify the Zephyr checkout that the examples build
against. Apply them after `west update`, from the workspace root:

```sh
python zephyr-suniv-examples/patches/apply.py zephyr
python zephyr-suniv-examples/patches/apply.py zephyr status
```

| Series | Target | Used by | Upstream status |
| --- | --- | --- | --- |
| [esp_hosted_mcu](esp_hosted_mcu/README.md) | Zephyr v4.5.0 | `applications/esp-hosted`; `applications/reel_diagnostics` (planned) | `0001` local-only; `0002`-`0004` pending upstream |
| [usbd_hid](usbd_hid/README.md) | Zephyr v4.5.0 | `drivers/usb_hid` | Local fix for cancelled OUT transfers |
| [usbd_msc](usbd_msc/README.md) | Zephyr v4.5.0 | `drivers/usb_msc`, `applications/video_player` | Local fixes for INQUIRY fields and endpoint shutdown |
