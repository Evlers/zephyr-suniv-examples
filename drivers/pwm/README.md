# pwm

Evlers Reel（Allwinner F1C100S）背光 PWM 验收示例。PWM 通道、周期和极性来自
板级 devicetree 的 `backlight` 节点，与显示驱动使用同一路 PWM：

- 控制器：suniv 两通道 PWM，基址 `0x01c21000`；
- 通道：PWM1，PE6，引脚复用功能 3；
- 背光：U7 RY3730 升压使能，R44 100K 下拉；Zephyr 极性为
  `PWM_POLARITY_NORMAL`（参考 BSP 的 “inverted” 命名对应硬件 ACT_STATE=1）；
- 默认周期：1 ms（1 kHz，参考 BSP 值；24 MHz 下 24000 计数）；
- 0% 时保留通道使能、duty=0，使 PE6 输出无效低电平；直接关断通道会让
  引脚停在有效高电平，背光反而保持点亮。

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

## 验收

1. `info` 显示 `ready: yes`，通道 1、周期 1000000 ns；
2. `set 0`/`off` 后背光完全熄灭；`set 100` 最亮；50% 亮度居中；
3. 反复 0→100→0 无闪烁、无残留高电平；`sweep` 全程平滑；
4. 用示波器确认 PE6 占空比、极性、1 ms 周期和 0% 时保持低电平；
5. 记录实测波形和面板亮度，未实机项明确标注。

## 实测（2026-12-04，Evlers Reel，FEL RAM）

- `pwm_test info`：`pwm@1c21000`，通道 1，周期 1000000 ns，ready yes；
- 寄存器 `0x01c21000` / `0x01c21008`（显示示例 `brightness 0/128/255`）：

| 命令 | CTRL | 周期/占空比寄存器 |
| --- | --- | --- |
| `set 0` / `off` | `0x103f8000`（EN/ACT_STATE/CLK_GATING 保持） | `0x5dbf0000` |
| `set 50` / 128 | `0x103f8000` | `0x5dbf2ee0` / `0x5dbf2f0f` |
| `set 100` / 255 | `0x103f8000` | `0x5dbf5dc0` |

- 现场确认 0% 和 `blank on` 背光熄灭、100% 最亮；1 kHz 后闪烁消失。
- 示波器确认 PE6 波形正常：占空比、极性和 1 ms 周期符合预期，0% 时保持低电平。

## 状态

- 驱动、板级 DTS、独立示例已完成；
- 0%/100%/blank 背光行为和示波器波形已在 Evlers Reel 确认。
