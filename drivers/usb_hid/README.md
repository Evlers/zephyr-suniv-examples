# usb_hid

MangoPi R3（F1C200s/suniv）USB OTG device 模式的自定义 HID 示例。设备枚举为
vendor-defined HID（Usage Page `0xFF00`，Usage `0x01`），Input/Output/Feature
各 64 字节，不使用 Report ID。

## 构建

```sh
west build -p always -b mangopi_r3/f1c200s -d build/usb-hid \
    zephyr-suniv-examples/drivers/usb_hid
```

## 命令

```text
hid status        # iface_ready、rx/tx 计数、最近报告类型和 CRC
hid send [seed]   # 主动发送一个 Input 报告：byte(i) = (i*37 + seed) & 0xff
```

## 说明

- 不是键盘/鼠标，不实现 boot protocol；Feature/Output 报告会原样作为 Input
  报告回送。
- VID:PID 为 `2fe3:0003`；宿主可用系统 HID 工具或 `hid.dll` 按 64 字节报告
  测试。
- `hid send` 前宿主应先打开 HID 句柄并保持读取；否则设备可能返回错误，
  `hid status` 的 `errors` 会增加。
