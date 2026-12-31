# cir

CIR 红外接收示例。MangoPi R3 使用 PE11（IR_RX，复用功能 4）外接三脚
红外接收头；suniv CIR 控制器按 `ir_clk / 64` 采样并记录脉冲/间隔长度，
驱动解码 NEC、扩展 NEC 和 NEC32 帧（含重复帧），通过 Zephyr input 子系统
上报扫描码和按键事件。

## 接线

- 红外接收头（VS1838B/TSOP 等 38 kHz 解调型）VCC 接 3.3 V、GND 接地，
  OUT 接 MangoPi R3 排针 PE11。
- PE11 的另一功能 2 是 CSI 摄像头 XCLK。本示例 overlay 不启用 CSI
  （SoC dtsi 中默认 disabled），只把 PE11 配成功能 4 IR_RX；控制台仍在
  UART1（PA2/PA3），不受影响。
- 解调型接收头在有载波时输出低电平，驱动默认开启硬件极性反转（RPPI）。
  若前端为反相输出（有载波时高电平），在 overlay 的 `&cir` 节点加入
  `allwinner,rx-active-high;`。
- 接收头输出线尽量短并远离电源噪声。噪声滤除默认丢弃不超过 1 个采样
  （8 us）的毛刺，可通过 `allwinner,noise-threshold` 调整（0～61）。

## 构建

```sh
west build -p always -b mangopi_r3/f1c200s -d build/cir \
    zephyr-suniv-examples/drivers/cir
```

其他板子没有 R3 overlay 时也可以构建，启动后提示 CIR 节点未启用。

## 运行

```text
device list
cir_info
cir_stats
```

`device list` 中应有 `cir@1c22c00 (READY)`。遥控器对准接收头按键，串口打印
解码结果：

```text
cir: scancode 0x000045
```

`cir_info` 显示设备状态和计数器，`cir_stats` 只显示计数器：

```text
cir@1c22c00: ready
bytes=123 packets=1 frames=1 repeats=0 errors=0 overflows=0 drops=0 last=0x000045
```

- `frames` / `repeats`：成功解码的数据帧和重复帧数量；按键长按会持续增加
  `repeats`。
- `errors`：帧同步、位宽或校验失败；偶发增长通常表示红外信号有毛刺或遮挡，
  坏帧会被丢弃并从下一帧重同步；`overflows`：硬件 FIFO 溢出；`drops`：
  驱动软件队列满丢弃。后两者正常应为 0。
- `last`：最近一次解码的 24/32 位扫描码。

## 延迟与重复帧

示例不做滤波或去重：按一次键后遥控器先发一个完整 NEC 帧（数据相关，通常约
68 ms），驱动在最后一个脉冲后等空闲超时（默认 12 ms，ITHR=11）确认帧结束
再上报，所以从按下到串口第一行打印约 80～90 ms。长按期间遥控器每约 108 ms
发送一个 NEC 重复帧，驱动每个重复帧都会重新上报扫描码和 `key down`，日志
随之周期重复；松开后经过 `allwinner,key-release-ms`（默认 160 ms，需大于
108 ms 重复周期）才上报 `key up`。

如遥控器帧内间隔较大，可增大 `allwinner,idle-timeout-us`（例如 25000，
ITHR=24，结束延迟增加约 14 ms）；不要设为 4500 us 以下，否则 NEC 的 4.5 ms
引导间隔会被误判为帧结束。

示例的 `prj.conf` 使用 `CONFIG_LOG_MODE_IMMEDIATE=y`：`printk` 会走 Zephyr
日志子系统，默认延迟日志要攒够 10 条或等 1 s 定时器才输出，单次按键的
1～2 行日志会被拖慢约 1 s。关闭延迟日志后按键日志即时输出。

## 按键映射

驱动默认只上报扫描码（`INPUT_EV_MSC` / `INPUT_MSC_SCAN`）。在
[boards/mangopi_r3_f1c200s.overlay](boards/mangopi_r3_f1c200s.overlay) 的
`&cir` 节点加入 `keymap` 即可把扫描码映射为 `INPUT_KEY_*` 键值，例如：

```c
#include <zephyr/dt-bindings/input/input-event-codes.h>

&cir {
        keymap = <
                0x000045 INPUT_KEY_POWER
                0x000046 INPUT_KEY_MUTE
        >;
};
```

扫描码编码与 Linux rc-core 一致：普通 NEC 为
`(address << 8) | command`，扩展 NEC 为
`(address << 16) | (not_address << 8) | command`，NEC32 为
`(not_address << 24) | (address << 16) | (not_command << 8) | command`。
映射到按键后，新帧上报按下，重复帧重新上报按下并续期释放定时器，
`allwinner,key-release-ms`（默认 160 ms，大于 NEC 约 108 ms 的重复周期）
内没有新帧则上报释放。未映射的扫描码仍通过 `INPUT_MSC_SCAN` 上报。

## 调试

怀疑时序或未知协议时可用 trace 构建查看每个合并后的脉冲/间隔（us）和
解码结果：

```sh
west build -p always -b mangopi_r3/f1c200s -d build/cir-trace \
    zephyr-suniv-examples/drivers/cir -- -DCONFIG_CIR_SUNIV_TRACE=y
```

当前解码器覆盖 NEC/NECX/NEC32（含重复帧），尚未解码 RC5/RC6 等其它协议；
这些协议可用 trace 观察原始脉宽后再扩展译码器。
