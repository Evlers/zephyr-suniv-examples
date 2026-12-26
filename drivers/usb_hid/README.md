# usb_hid

MangoPi R3（F1C200s/suniv）USB OTG device 模式的自定义 HID 示例。设备枚举为
vendor-defined HID（Usage Page `0xFF00`，Usage `0x01`），Input/Output/Feature
各 64 字节，不使用 Report ID。

## 构建

先应用 [USB HID 补丁](../../patches/usbd_hid/README.zh-CN.md)。

```sh
west build -p always -b mangopi_r3/f1c200s -d build/usb-hid \
    zephyr-suniv-examples/drivers/usb_hid
```

## 命令

```text
hid status        # iface_ready、rx/tx 计数、最近报告类型和 CRC
hid send [seed]   # 主动发送一个 Input 报告：byte(i) = (i*37 + seed) & 0xff
```

电脑端按 VID:PID `2fe3:0003` 打开设备并持续读取，再执行 `hid send`。
Feature 和 Output 报告会原样回送为 Input 报告。发送失败时用 `hid status` 查看错误计数。
