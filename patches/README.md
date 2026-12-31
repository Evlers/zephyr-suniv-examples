# Zephyr patch series

[简体中文](README.zh-CN.md) | English

These patches target Zephyr v4.5.0. Run the following commands from the workspace root
after `west update`. The script stages the changes in the Zephyr checkout.

```sh
python zephyr-suniv-examples/patches/apply.py zephyr
python zephyr-suniv-examples/patches/apply.py zephyr status
```

| Series | Used for |
|---|---|
| [esp_hosted_mcu](esp_hosted_mcu/README.md) | ESP-Hosted Wi-Fi configuration, SPI receive queues and dual-band scans |
| [usbd_hid](usbd_hid/README.md) | Transfer cancellation on USB HID devices |
| [usbd_msc](usbd_msc/README.md) | USB MSC device mode, including RAM disks and shared storage |
| [ov5640](ov5640/README.md) | OV5640 DVP YUYV output for CSI capture. Optional for RGB565. |

Use `--series <name>` to select one series. For example, to revert the HID patch run
`python zephyr-suniv-examples/patches/apply.py zephyr revert --series usbd_hid`.
