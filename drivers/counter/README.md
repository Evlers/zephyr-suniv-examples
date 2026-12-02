# counter

suniv timer1/timer2 counter 测试 app。timer1 是系统 clocksource，暴露为
只读 counter；timer2 是通用 counter，支持 free-running、periodic、one-shot
和单通道 alarm。timer0 仍由 system clock 驱动独占。

## 硬件/驱动

- 寄存器块 `0x01c20c00`，timer0/1/2 分别位于 `+0x10/+0x20/+0x30`；
- timer1 IRQ 14，只读；timer2 IRQ 15，完整 counter；
- 输入 24 MHz，驱动配置 `/2`，counter 频率 12 MHz；
- DT：`timer0` 节点是父节点，下面挂 `timer1`/`timer2` 子节点
  （`allwinner,suniv-timer-channel`），子节点 `reg` 是通道号，不是 MMIO 地址；
- 驱动：`counter_suniv`，
  `CONFIG_COUNTER_SUNIV` 由 `CONFIG_COUNTER` + DT 子节点选中。

## 测试方法

```text
counter_info
counter_read
counter_alarm 10
timer periodic timer2 10000
timer oneshot timer2 0 10000
timer stop timer2
```

- `counter_info`：打印 timer1/timer2 的设备名、频率、通道数、top、当前值；
  并验证 timer1 的 `counter_start` / `counter_set_top_value` 返回 `-ENOTSUP`
- `counter_read`：用 timer1 测量 1 ms busy-wait 的 cycle 差，然后启动 timer2、
  等待 1 ms、读 timer2 的 elapsed cycles
- `counter_alarm <ms>`：timer2 单次相对 alarm，等待回调
- `timer periodic` / `timer oneshot`：使用 Zephyr 自带 counter shell
- `timer stop timer2`：停止 timer2

## 实测结果（2026-11-28）

完整串口记录：下方[串口记录](#串口记录)。

```text
counter_info  → channel@1: freq=12000000 channels=0 top=0xffffffff
                channel@2: freq=12000000 channels=1 top=0xffffffff
                timer1 counter_start → -ENOTSUP
counter_read  → timer1 1 ms delta: 12037 cycles
                timer2 1 ms elapsed: 12008 cycles
counter_alarm 10 → 120000 cycles, callback after 120120 timer1 cycles
timer periodic timer2 10000 → triggered 10 times
timer oneshot timer2 0 10000 → Alarm triggered
```

## 限制

- timer1 只读，不能应用层重配置或做 alarm；它必须保持为 system clocksource。
- timer2 的 alarm 是相对（relative）模式，暂不支持
  `COUNTER_ALARM_CFG_ABSOLUTE`；同一时刻只支持一个 alarm channel。
- timer2 的 periodic top callback 与 alarm 不能同时启用；设置 alarm 会清掉
  periodic top callback。
- timer1/timer2 当前都使用 12 MHz（24 MHz / 2），与 system tick 一致。

## 串口记录

<details>
<summary>serial-test.txt</summary>

```text
*** Booting Zephyr OS build v4.5.0 ***
Hello F1C200s / MangoPi R3 from Zephyr (mangopi_r3/f1c200s)

counter_info
channel@1: freq=12000000 Hz channels=0 top=0xffffffff value=59990673 max_top=0xffffffff
channel@2: freq=12000000 Hz channels=1 top=0xffffffff value=0 max_top=0xffffffff
timer1 counter_start -> -134 (expected -ENOTSUP)
timer1 counter_set_top_value -> -134 (expected -ENOTSUP)

counter_read
timer1 1 ms delta: 12037 cycles (12 MHz expected ~12000)
timer2 1 ms elapsed: 12008 cycles (12 MHz expected ~12000)

counter_alarm 10
timer2 alarm: 10000 us requested, 120000 cycles, callback after 120120 cycles

timer periodic timer2 10000
timer2: periodic timer triggered for 10 times

timer oneshot timer2 0 10000
timer2: Alarm triggered

timer stop timer2
Timer Stopped
```

</details>
