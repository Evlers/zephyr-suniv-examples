# minimal

最小系统 app（M0–M3）：UART1 控制台、timer tick、suniv INTC、ARMv5 flat MMU +
I/D cache、串口 shell、看门狗 reboot。不包含 SPI/文件系统驱动。

## 测试方法

串口接 UART1（PA2/PA3），115200 8N1：

预期输出：

```text
*** Booting Zephyr OS build v4.5.0 ***
Hello from Zephyr (mangopi_r3/f1c200s)
uart:~$
tick
tick
...
```

在 shell 里验证：

```text
help
kernel version
device list
fel
```

`kernel reboot cold` 会经 suniv 看门狗复位；如果 SPI NOR 的 `0x0` 有
bootloader 和有效镜像，复位会再次启动该镜像。要回到 FEL，用应用 shell 的
`fel`（写 boot mailbox），或者保持 `0x0` 启动区为空。

## 实测结果（2026-11-27）

- `tick` 间隔约 1.002 s；
- UART 控制台、timer0 tick、suniv INTC、MMU + I/D cache 正常；
- shell 为中断驱动（UART1 IRQ 2），`help`、`kernel version`、`device list` 正常；
- `device list` 只有 `serial@1c25400 (READY)`，没有 spi/flash（驱动按 app 关闭）；
- `fel` → FEL 闭环验证通过。

### DT 驱动接入回归（2026-11-27）

UART1 已改为通过 DT 的 `pinctrl-0`/`clocks`/`resets` 引用 suniv pinctrl/
clock/reset 驱动，`soc.c` 不再直接写 UART 的 PIO/CCU。完整记录见
下方[串口记录](#串口记录)：

```text
device list → clock-controller / reset-controller / serial@1c25400 全部 READY
banner、uart:~$、tick 正常
```

### timer1/timer2 counter 接入（2026-11-28）

timer 驱动改为标准 system clock 驱动后，board defconfig 同时
启用 `CONFIG_COUNTER=y`；min app 的 `device list` 现在还会显示 timer1/timer2
两个 counter 设备。timer1 只读（系统 clocksource），timer2 支持 alarm；
专门的测试见 [counter](../../drivers/counter/README.md)。当前设备列表
记录见下方[串口记录](#串口记录)：

```text
channel@2 (READY) → timer2
channel@1 (READY) → timer1
```

## 串口记录

以下记录采集于 FEL-only 流程；如果 Flash `0x0` 已有 bootloader，回 FEL 使用
应用 shell 的 `fel`。

<details>
<summary>serial-dt.txt</summary>

```text
*** Booting Zephyr OS build v4.5.0 ***
Hello F1C200s / MangoPi R3 from Zephyr (mangopi_r3/f1c200s)

device list
devices:
- clock-controller (READY)
  DT node labels: cctl
- reset-controller (READY)
  DT node labels: rctl
- serial@1c25400 (READY)
  DT node labels: uart1
```

</details>

<details>
<summary>serial-counter.txt</summary>

```text
device list
devices:
- clock-controller (READY)
  DT node labels: cctl
- reset-controller (READY)
  DT node labels: rctl
- serial@1c25400 (READY)
  DT node labels: uart1
- channel@2 (READY)
  DT node labels: timer2
- channel@1 (READY)
  DT node labels: timer1
kernel version
Zephyr version 4.5.0
```

</details>
