# suniv LRADC

使用 Zephyr ADC API 读取 F1C100s/F1C200s 专用的 `LRADC0`。驱动使用 continue
mode、250 Hz 连续转换，`adc_read()` 返回 `DATA0` 的最新 6-bit 原始值；当前
不使用 data-ready 中断。通道 0 提供 6-bit 单端原始值，电压估算按 2.0 V 标称
参考计算。精度验证以板上实测电压和原始值为准。

## 构建

从 west 工作区根目录执行。

```sh
source meta/env.sh
west build -b lichee_nano/f1c100s \
    -d zephyr-suniv-examples/build/lradc-nano zephyr-suniv-examples/drivers/lradc
west build -b mangopi_r3/f1c200s \
    -d zephyr-suniv-examples/build/lradc-r3 zephyr-suniv-examples/drivers/lradc
```

## 上板验证

1. 将板上的 `LRADC` 焊盘接到可调低压源，信号源与板共地。用万用表核对
   输入电压，范围 0～2.0 V。不要直接接 3.3 V 或电池电压。若用电阻分压，
   在 LRADC 焊盘上量实际电压。
2. 通过 FEL 将镜像加载到 DDR，打开板级 UART 控制台（115200 8N1）。
   示例上电读取一次并打印原始值、估算电压和设备名。
3. 在 shell 里测试几档电压，例如接地、约 0.5 V、约 1.0 V、约 1.5 V，再回到
   接地。每档重复读取，检查原始值在 0～63 内、随输入单调变化，并能随电压回落。
   2.0 V 标称参考下，0.5/1.0/1.5 V 约为 16/32/48 个码，实际值由板上测量确定。

```text
adc adc@1c23400 resolution 6
adc adc@1c23400 read 0
```

ADC 以 250 Hz continue mode 连续转换；`adc_read()` 返回 `DATA0` 的最新值，
`read_async()` 读取当前值后立即完成。按键分压和按键事件不在 ADC API 内；
需要按键时可以另接 `adc-keys`，或后续增加 LRADC 按键中断驱动。

## 状态

- `lichee_nano/f1c100s` 和 `mangopi_r3/f1c200s` 完整构建通过，包含
  `CONFIG_ADC_ASYNC=y` 配置。
- `mangopi_r3/f1c200s` 实板验证 ADC 读取：上电读到 raw=63、nominal 1968 mV；
  接地时 raw=0，`adc` shell 重复读能跟随输入变化。
- 未使用 data-ready IRQ；当前驱动不提供按键中断、keymap 或 hold key 功能。

[参考板 Nano 原理图](https://dl.sipeed.com/LICHEE/Nano/HDK/lichee_nano_8.16%28Schematic%29.pdf) ·
[参考板 R3 原理图](https://mangopi.org/_media/periph-r3.pdf)
