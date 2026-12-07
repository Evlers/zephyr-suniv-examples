# suniv LRADC

使用 Zephyr ADC API 读取 F1C100s/F1C200s 的 `LRADC0`。驱动使用 continue
mode、250 Hz 连续转换，`adc_read()` 返回 `DATA0` 的最新 6-bit 原始值。

## 构建

```sh
source meta/env.sh
west build -b lichee_nano/f1c100s \
    -d zephyr-suniv-examples/build/lradc-nano zephyr-suniv-examples/drivers/lradc
west build -b mangopi_r3/f1c200s \
    -d zephyr-suniv-examples/build/lradc-r3 zephyr-suniv-examples/drivers/lradc
```

## 命令

```text
adc adc@1c23400 resolution 6
adc adc@1c23400 read 0
```

## 说明

- LRADC0 输入范围 0～2.0 V；不要直接接 3.3 V 或电池电压，信号源与板共地。
- `adc_read()` 返回最新转换值；`read_async()` 读取当前值后立即完成。
- 当前驱动不使用 data-ready IRQ，也不提供按键中断、keymap 或 hold key；
  需要按键时可以另接 `adc-keys`。
