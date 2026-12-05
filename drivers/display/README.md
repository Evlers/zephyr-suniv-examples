# display

Evlers Reel（Allwinner F1C100S）RGB 显示验收示例。使用 Zephyr 标准 Display API，
验证 DEBE 扫描、TCON0 时序、Polcd P0397BR009-V5-CTP（ST7701S）初始化和
VSYNC 双缓冲换帧。

## 硬件

- SoC：F1C100S，DEBE `0x01e60000`，DEFE `0x01e00000`，TCON `0x01c0c000`；
  DEBE/DEFE 使用 PLL_VIDEO 297 MHz（参考设计实际分频为 /1）；
- 面板：P0397BR009-V5-CTP，480×800，RGB565 接线（R=D19..D23，
  G=D10..D15，B=D3..D7），P0397BR009-V5-CTP（ST7701S 控制器）；
- 时序：16 MHz，HBP 8 / HFP 40 / HSW 2，VBP 8 / VFP 12 / VSW 2，
  HSYNC/VSYNC 高有效，DE 高有效，DCLK 下降沿；
- 控制：CS=PE11，SCK=PA2，SDA=PA1，RST=PE9（低有效），均为 9-bit
  三线软件时序；这些 GPIO 和 P0397BR009 初始化序列属于独立的
  `polcd,p0397br009` panel 设备，panel 在 POST_KERNEL 自行初始化；
  DEBE/TCON 驱动和 display 节点都不包含面板命令，也不引用 panel；
- panel 节点可选：不需要初始化或控制通道的面板可以不提供 panel
  节点，DEBE/TCON 直接启动扫描；
- 面板 CS 为低有效，panel 驱动按 `GPIO_ACTIVE_LOW` 逻辑使用 1 选中、0 释放；
  TCON0_IO_POL bit25/24 是 HSYNC/VSYNC **反相**控制，参考时序为非反相；
  面板初始化序列与参考 BSP 一致，不额外发送 0x3A 格式命令；
- 背光：PWM1/PE6，RY3730，默认 1 ms 周期（1 kHz，参考 BSP 值）；背光由独立的
  `allwinner,suniv-pwm-backlight` 设备控制，display 节点通过 `backlight`
  phandle 引用；
- 当前帧缓冲：2 × 480×800×2 B = 1.5 MiB，位于 DRAM；DEBE 直接扫描，
  帧缓冲拷贝使用 **DDMA4**；NDMA0/1 是 SPI0 RX/TX，NDMA2/3 是 codec
  TX/RX，互不占用；
- 初始化按 Zephyr display.h 处于消隐：TCON/DEBE 停止、背光关闭。消隐期间
  `display_write`/`display_clear`/`display_read` 仍可操作 back buffer，内容
  保留，且不等待 VSYNC、不产生 frame drop；
- `display_blanking_off` 把最新 back 设为扫描帧，等待 DEBE load 完成（新帧
  就绪）后才恢复用户亮度并点亮背光；亮度 0 保持关闭；
- 正常换帧：写 back -> 等 VSYNC -> 手动装载地址并等待 START 清零 -> 只有
  装载确认成功才交换 front/back、回拷和增加 frames/swaps；VSYNC 超时仍按
  原语义丢弃本帧；
- DEBE 装载超时返回 `-ETIMEDOUT`，不交换索引、不回拷、不增加 frames/
  swaps；驱动先停止 DEBE，恢复旧 front 地址并确认装载成功后才允许复用
  back。超时计入 `debe_load_timeouts`/`frame_drops`；
- `display_test stats` 显示 frames/swaps/vsync/vsync_timeouts/
  debe_load_timeouts/frame_drops/dma_copies/dma_fallbacks/front/back/
  brightness/blanked。
- `TCON_GINT0` bit15 是 W0C（写 0 清），bit31 是 VBlank 使能；ISR 只清
  已处理的 bit15，其他位按读回值保留，不能整寄存器写 bit15 或把 bit31 写 0。

## 构建

```sh
# 普通显示验收
west build -p always -b evlers_reel/f1c100s \
    -d zephyr-suniv-examples/build/evlers-reel-display \
    zephyr-suniv-examples/drivers/display

# 显示 + SPI NOR DMA 并发验收（trace 证明 SPI RX DMA）
west build -p always -b evlers_reel/f1c100s \
    -d zephyr-suniv-examples/build/evlers-reel-display-spi-dma \
    zephyr-suniv-examples/drivers/display -- \
    -DEXTRA_CONF_FILE=display-spi-dma.conf
```

## 命令

```text
display_test info
display_test stats
display_test bars
display_test partial
display_test solid f800
display_test color 255 128 0
display_test brightness 128
display_test blank on
display_test blank off
display_test stress 5000
display_test read
display_test clear
```

## 验收

1. `info` 显示 480×800、RGB565 和 framebuffer 地址；
2. `bars` 的 7 条彩条颜色/顺序正确，无偏移、无撕裂；`partial` 连续写
   64×64 红块，验证局部刷新和换帧后 back 缓冲同步；
3. `solid`/`color` 全屏颜色正确，R/G/B 通道无交换；
4. 连续快速执行 `bars`/`solid`，观察 VSYNC 换帧，无撕裂；
5. 初始 `stats` 应显示 `blanked=1`、`swaps=0`、PWM 输出低/背光关闭；`blank off` 后
   `swaps` 增加、恢复保存的亮度；
6. 消隐期间执行 `bars`/`clear`/`read`：内容保留、`frames` 增加但 `swaps`
   不变、`vsync_timeouts`/`frame_drops` 不增加；`blank off` 后显示最新帧；
7. `brightness 0/128/255` 在消隐期间只保存，解除消隐后 PWM 周期/占空比分别为
   `0x5dbf0000`/`0x5dbf2f0f`/`0x5dbf5dc0`；
8. `devmem 0x01e60800 32 0` 后执行 `solid`/`clear`：应返回 `-ETIMEDOUT`
   （当前 shell 显示 -116），frames/swaps/front/back 不变，
   `debe_load_timeouts`/`frame_drops` 增加；下一帧应恢复正常；
9. SPI DMA 构建中先 `stress 5000`，再 `flash read 0x0 256`：串口应出现
   `RX DMA active`，读取内容与当前 NOR 快照一致，`dma_copies` 增加、
   `dma_fallbacks=0`，无 VSYNC timeout/drop；
10. 记录串口日志、实际时序（示波器/逻辑分析仪）和面板照片。

## 实测（2026-12-04，Evlers Reel，FEL RAM）

最终修复前曾出现黑屏/花屏，现场定位到三个面板侧问题并已修复：

- panel CS 是 `GPIO_ACTIVE_LOW`，原驱动按 active-high 逻辑翻转，实际从未选中面板；
- TCON0_IO_POL bit25/24 是 HSYNC/VSYNC 反相位，原代码在“高有效”时反而置位，
  导致花屏；现与参考 BSP 一样保持非反相；
- 背光 0% 时原 PWM 驱动直接关断通道，PE6 停在有效高电平，背光不灭；现保持
  通道使能、duty=0，并采用参考 BSP 的 1 kHz 周期。


最终实测：

- 初始：`frames=1 swaps=0 vsync=0 vsync_timeouts=0 debe_load_timeouts=0
  frame_drops=0 dma_copies=1 dma_fallbacks=0 front=0 back=1 brightness=128
  blanked=1`；PWM `0x103f8000 / 0x5dbf0000`（duty=0，背光关）。
- `blank off`：`frames=1 swaps=1`，`brightness=128`；PWM
  `0x103f8000 / 0x5dbf2f0f`（1 ms 周期，128/255 占空比）。
- 消隐中 `brightness 100` + `bars`：`frames` 增加、`swaps` 不变、
  `vsync_timeouts=0 frame_drops=0`；`read` 为 `ffff`，`clear` 后为 `0000`。
- `brightness 0/128/255` 现场确认背光关/中/最亮；`blank on/off` 现场确认
  熄灭/恢复；1 kHz 后闪烁消失。
- DEBE load fault injection（`devmem 0x01e60800 32 0`）：`solid` 返回
  `-116`，frames/swaps/front/back 不变，`debe_load_timeouts`/`frame_drops`
  增加；下一帧恢复。`clear` 同样返回 `-116`，下一帧恢复。
- SPI NOR DMA 并发：启动 trace
  `spi_suniv: dma_ready rx=1 tx=1 rxch=0 txch=1 slot=4`、
  `spi_suniv: RX DMA active (1 block(s))`；`stress 5000` 期间
  `flash read 0x0 256` 与当前 NOR 快照逐字节一致；
  `frames=49 swaps=49 dma_copies=98 dma_fallbacks=0`，无 timeout/drop。
- 官方 LVGL 示例构建通过（RAM 2,309,180 B），FEL 启动后
  `display@1e60000 READY`；现场确认 Hello World 清晰、无闪烁/动态噪点。
  构建仅有 board defconfig `PWM=n` 被 display 选为 `y` 的 Kconfig warning。

示波器波形、极限亮度和长时间稳定性仍可后续检查。

### Panel 自初始化迁移回归（2026-12-04，Evlers Reel）

panel 驱动已移到独立的 `zephyr-components` 模块，panel 在 `POST_KERNEL`
自行初始化，display 节点不再引用 panel。重新构建并 FEL 启动后：

- `device list`：`panel (READY)`、`display@1e60000 (READY)`；
- 初始 `stats`：`frames=1 swaps=0 vsync=0 vsync_timeouts=0
  debe_load_timeouts=0 frame_drops=0 dma_copies=1 dma_fallbacks=0
  front=0 back=1 brightness=128 blanked=1`；
- `bars` + `blank off`：`frames=2 swaps=1 vsync=83`，无 timeout/drop，
  `blanked=0`；
- `partial` / `solid f800` / `color 0 255 0`：`frames=11 swaps=10
  vsync=1186`，无 timeout/drop，`dma_fallbacks=0`；
- `blank on/off`：`blanked` 正确切换，`blank off` 后 `swaps=11`；
- `brightness 0/255/128` 正常；
- `stress 2000`：`frames=29 swaps=29 vsync=2005`，无 timeout/drop，
  `dma_copies=51`；
- 最后 `bars`：`frames=30 swaps=30 vsync=2404`，`dma_copies=53`，
  `blanked=0`，彩条留在面板上。

## 状态

- 驱动、DTS、独立示例已完成；三项高优先级问题以及现场发现的面板 CS/同步极性/
  背光 0% 问题均已修复并完成 Evlers Reel 实机回归；
- panel 驱动已迁移到 `zephyr-components` 模块，自初始化路径已在 Evlers Reel
  验证；
- 彩条颜色顺序和 LVGL 画面已在 Evlers Reel 确认正常。