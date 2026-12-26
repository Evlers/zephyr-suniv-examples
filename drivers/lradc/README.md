# LRADC

使用 `adc` 读取 LRADC0 的 6 位原始值（0–63），控制器以 250 Hz 连续采样。

**输入范围为 0–2.0 V。** 信号源和板子须共地，禁止直接接入 3.3 V 或电池电压。

## 构建

```sh
west build -b lichee_nano/f1c100s \
    -d build/lradc-nano zephyr-suniv-examples/drivers/lradc
west build -b mangopi_r3/f1c200s \
    -d build/lradc-r3 zephyr-suniv-examples/drivers/lradc
```

## 命令

```text
adc adc@1c23400 resolution 6
adc adc@1c23400 read 0
```

读取返回最近一次转换结果。若要按电压区间识别按键，可配合 `adc-keys`。
