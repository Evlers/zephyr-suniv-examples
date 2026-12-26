# usb_cdc_acm

MangoPi R3 通过 J2 枚举为 USB 虚拟串口，打开后发送欢迎信息并原样回传收到的字节。
J3 是独立的 CH340E 控制台。

## 构建

```sh
west build -p always -b mangopi_r3/f1c200s -d build/usb \
    zephyr-suniv-examples/drivers/usb_cdc_acm
```

默认使用高速模式。强制全速时同时关闭 `CONFIG_UDC_MUSB_SUNIV_HIGH_SPEED` 和
`CONFIG_USBD_MAX_SPEED_HIGH`。

## Linux 端回环

用 `dmesg | tail` 查找实际设备名，以下以 `/dev/ttyACM0` 为例。

```sh
stty -F /dev/ttyACM0 raw -echo
cat /dev/ttyACM0 &
reader=$!
printf 'hello mango\r\n' > /dev/ttyACM0
```

收到回显后，执行 `kill "$reader"` 结束后台读取。需要返回 FEL 时在 J3 控制台执行 `fel`。
