# pwm

Evlers Reel 背光 PWM 示例。PWM 通道、周期和极性来自板级 devicetree 的
`backlight` 节点，与显示驱动共用同一路 PWM。

## 构建

```sh
west build -p always -b evlers_reel/f1c100s \
    -d zephyr-suniv-examples/build/evlers-reel-pwm \
    zephyr-suniv-examples/drivers/pwm
```

## 命令

```text
pwm_test info
pwm_test set 0
pwm_test set 50
pwm_test set 100
pwm_test off
pwm_test sweep
```

## 说明

- 背光使用 PWM1、PE6（复用功能 3）；默认周期 1 ms（1 kHz）。
- 0% 时保留通道使能、duty=0，使 PE6 输出无效低电平；直接关断通道会让引脚
  停在有效高电平，背光反而保持点亮。
- `off` 与 `set 0` 都会熄灭背光。
