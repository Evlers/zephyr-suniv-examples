# gpio

suniv PIO GPIO smoke test：PA–PF 六个 bank 的 GPIO API、GPIO shell 和 PE0
边沿中断自测。

## 硬件/驱动

- PIO 基址 `0x01c20800`，6 个 bank，bank stride `0x24`：
  - PA `0x1c20800`、PB `0x1c20824`、PC `0x1c20848`
  - PD `0x1c2086c`、PE `0x1c20890`、PF `0x1c208b4`
- 每个 bank 是独立 GPIO 设备，`#gpio-cells = <2>`；
- PA/PB/PC 没有 bank 中断；PD/PE/PF 分别使用 INTC IRQ 38/39/40，
  PIO 中断块在 `0x200 + n * 0x20`；
- 驱动：`gpio_suniv`，binding `allwinner,suniv-gpio`；
- 每个 bank 节点带 `clocks = <&cctl CLK_BUS_PIO>`，驱动初始化时打开 PIO gate；
- `gpio-banks` 是 `simple-bus` 容器，避免和同地址的 `pinctrl@1c20800`
  产生 unit-address 冲突；
- 支持输入/输出、内部上下拉、输出初值、toggle 和 PD/PE/PF 的边沿/电平中断；
  不支持 open-drain/open-source（`GPIO_SINGLE_ENDED` 返回 `-ENOTSUP`）。

## 测试

构建：

```sh
cd zephyr-suniv-examples
west build -b mangopi_r3 -d build/gpio drivers/gpio
```

PE0 在 MangoPi R3 的 P3 排针上，未连接板上外设，适合做 GPIO smoke test。
自测引脚可以通过 Kconfig 选择：

- `CONFIG_GPIO_TEST_BANK`：0=PA，1=PB，2=PC，3=PD，4=PE，5=PF，默认 4（PE）；
- `CONFIG_GPIO_TEST_PIN`：bank 内引脚号，默认 0。

例如 Lichee Nano 使用 PD0（PE0 是 UART0 RX，PE2 是 USB OTG ID，PA 没有
bank 中断）：

```sh
west build -p always -b lichee_nano/f1c100s -d build/gpio-nano drivers/gpio \
    -- -DCONFIG_GPIO_TEST_BANK=3 -DCONFIG_GPIO_TEST_PIN=0
```

```text
gpio devices
gpio conf gpioe 0 o1
gpio get gpioe 0
gpio set gpioe 0 0
gpio get gpioe 0
gpio conf gpioe 0 iu
gpio get gpioe 0
gpio conf gpioe 0 id
gpio get gpioe 0
```

边沿中断自测：

```text
gpio_irq_test
```

该命令把选定的 bank/pin 配置为输入、上拉和双边沿中断，然后通过直接切换
PIO 上/下拉寄存器制造下降沿和上升沿，最后关闭中断并打印回调次数。默认的
PE0 只在 MangoPi R3 排针上，不需要外部跳线；Lichee Nano 使用 PD0。
电平中断也可以由驱动配置，但测试不要用持续有效的电平，否则中断会不断重入。

## 实测结果（2026-11-30）

完整串口记录：下方[串口记录](#串口记录)。

- `device list` 中 6 个 GPIO bank 全部 READY；
- `gpio devices` 列出 `gpioa`–`gpiof`；
- PE0 输出高/低、`gpio set`、`gpio toggle` 的读回值正确；
- PE0 输入上拉读回 `1`，下拉读回 `0`；
- `gpio_irq_test` 返回 `irq_count=7`，PE0 双边沿中断和回调正常。
  该命令用双边沿中断，避免 level 中断持续有效导致中断风暴。

## 串口记录

<details>
<summary>serial-gpio.txt</summary>

```text
uart:~$ device list
devices:
- clock-controller (READY)
  DT node labels: cctl
- reset-controller (READY)
  DT node labels: rctl
- serial@1c25400 (READY)
  DT node labels: uart1
- gpio@1c208b4 (READY)
  DT node labels: gpiof
- gpio@1c20890 (READY)
  DT node labels: gpioe
- gpio@1c2086c (READY)
  DT node labels: gpiod
- gpio@1c20848 (READY)
  DT node labels: gpioc
- gpio@1c20824 (READY)
  DT node labels: gpiob
- gpio@1c20800 (READY)
  DT node labels: gpioa
- channel@2 (READY)
  DT node labels: timer2
- channel@1 (READY)
  DT node labels: timer1

uart:~$ gpio devices
Device           Other names
gpio@1c20800     gpioa
gpio@1c20824     gpiob
gpio@1c20848     gpioc
gpio@1c2086c     gpiod
gpio@1c20890     gpioe
gpio@1c208b4     gpiof

uart:~$ gpio conf gpioe 0 o1
uart:~$ gpio get gpioe 0
1
uart:~$ gpio set gpioe 0 0
uart:~$ gpio get gpioe 0
0
uart:~$ gpio conf gpioe 0 iu
uart:~$ gpio get gpioe 0
1
uart:~$ gpio conf gpioe 0 id
uart:~$ gpio get gpioe 0
0
uart:~$ gpio conf gpioe 0 o0
uart:~$ gpio toggle gpioe 0
uart:~$ gpio get gpioe 0
1
uart:~$ gpio toggle gpioe 0
uart:~$ gpio get gpioe 0
0
uart:~$ gpio_irq_test
PE0 edge-both: irq_count=7
```

</details>
