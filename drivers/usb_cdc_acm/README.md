# usb_cdc_acm

MangoPi R3（F1C200s/suniv）USB 2.0 OTG device 模式 CDC ACM 回环示例。
宿主打开虚拟串口后设备发送 banner，并把收到的每个字节原样回传。

## 构建

```sh
west build -p always -b mangopi_r3/f1c200s -d build/usb \
    zephyr-suniv-examples/drivers/usb_cdc_acm
```

## 命令

Linux 宿主（J2 接宿主 USB 口）：

```sh
dmesg | tail
ls -l /dev/ttyACM0
stty -F /dev/ttyACM0 raw -echo
cat /dev/ttyACM0 &
printf 'hello mango\r\n' > /dev/ttyACM0
```

设备侧回 FEL：

```text
kernel reboot cold
fel
```

## 说明

- J2 是 OTG micro-USB（VBUS、D-、D+、ID 悬空）；J3 是 CH340E console，
  不要混淆。
- 板上没有 ID/VBUS 检测，固件强制 B-device 角色并把 VBUS 报告为有效。
- 默认使用 High-Speed；强制 FS 时关闭 `CONFIG_UDC_MUSB_SUNIV_HIGH_SPEED`
  和 `CONFIG_USBD_MAX_SPEED_HIGH`。
