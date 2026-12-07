# minimal

最小系统应用：UART1 控制台、timer tick、suniv INTC、ARMv5 flat MMU +
I/D cache、串口 shell 和看门狗 reboot。

## 构建

```sh
west build -p always -b mangopi_r3/f1c200s \
    -d zephyr-suniv-examples/build/minimal \
    zephyr-suniv-examples/applications/minimal
```

## 命令

```text
help
kernel version
device list
fel
kernel reboot cold
```

## 说明

- 控制台是 UART1（PA2/PA3），115200 8N1。
- `fel` 通过 boot mailbox 回到 FEL。
- `kernel reboot cold` 经 suniv 看门狗复位；如果 SPI NOR 的 `0x0` 有有效
  bootloader/镜像，会再次启动该镜像。
