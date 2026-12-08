# display

RGB 显示示例。使用 Zephyr 标准 Display API，验证 DEBE 扫描、TCON0 时序、
面板初始化和 VSYNC 双缓冲换帧；`display_test scale` 额外验证 DE1.0 前端
（DEFE）的缩放和 YUV CSC。

## 构建

```sh
# 普通显示（Evlers Reel）
west build -p always -b evlers_reel/f1c100s \
    -d zephyr-suniv-examples/build/evlers-reel-display \
    zephyr-suniv-examples/drivers/display

# MangoPi R3，480x272 免初始化 RGB565 面板
west build -p always -b mangopi_r3/f1c200s \
    -d zephyr-suniv-examples/build/display-r3 \
    zephyr-suniv-examples/drivers/display

# Lichee Nano，480x272 RGB666 面板
west build -p always -b lichee_nano/f1c100s \
    -d zephyr-suniv-examples/build/lichee-nano-display \
    zephyr-suniv-examples/drivers/display

# Lichee Nano，24-bit RGB888 路由测试（关闭 uart0，console 移到 UART1）
west build -p always -b lichee_nano/f1c100s \
    -d zephyr-suniv-examples/build/lichee-nano-display-rgb888-24bit \
    zephyr-suniv-examples/drivers/display -- \
    -DEXTRA_DTC_OVERLAY_FILE=$PWD/zephyr-suniv-examples/drivers/display/boards/lichee_nano_rgb888_24bit.overlay

# 显示 + SPI NOR DMA 并发
west build -p always -b evlers_reel/f1c100s \
    -d zephyr-suniv-examples/build/evlers-reel-display-spi-dma \
    zephyr-suniv-examples/drivers/display -- \
    -DEXTRA_CONF_FILE=display-spi-dma.conf

# MangoPi R3，24-bit RGB888 路由（build-only，见下方说明）
west build -p always -b mangopi_r3/f1c200s \
    -d zephyr-suniv-examples/build/display-r3-rgb888-24bit \
    zephyr-suniv-examples/drivers/display -- \
    -DEXTRA_DTC_OVERLAY_FILE=$PWD/zephyr-suniv-examples/drivers/display/boards/mangopi_r3_rgb888_24bit.overlay
```

R3/Nano 的面板时序、`panel-format`/`framebuffer-format` 和
`chosen zephyr,display` 由示例自带的 `boards/<board>_<qualifier>.overlay`
提供，构建时自动应用；适配仓库的板级 DTS 只保留 LCD 连接器的引脚组。

## 命令

```text
display_test info
display_test stats
display_test bars
display_test gradient
display_test dither [on|off]
display_test scale [yuyv] [width height]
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

## 显示效果

| 命令 | 屏幕效果 |
| --- | --- |
| `display_test info` | 不改画面；串口打印设备名、分辨率、格式和 framebuffer 地址。 |
| `display_test stats` | 不改画面；串口打印 frames/swaps/vsync 超时、DEBE load 超时和 DMA 计数。 |
| `display_test bars` | 全屏 7 条纯色竖条：白、黄、绿、青、蓝、品红、黑；无网格。 |
| `display_test gradient` | 上半屏横向黑→白灰阶，下半屏红→黄→绿→青→蓝→品红→红彩色渐变；用于观察低色深面板的色带/阶梯。 |
| `display_test dither [on\|off]` | 不改画面；开关 TCON 的 FRM dither，不带参数时打印当前状态。`on` 恢复 `panel-format` 对应模式，`off` 写 `FRM_CTL=0`；驱动在 fb565 + p565 时默认关闭，其它组合默认开启。配合 `gradient` 对比阶梯感，只有 framebuffer 比面板深时才有明显差异（Nano：RGB888 framebuffer + RGB666 面板）。 |
| `display_test scale` | 在当前面板居中显示 8 条竖条测试图：白、黄、青、绿、品红、红、蓝、黑；1 像素白边和 32 像素白色网格。Evlers Reel 480x800 上是 480x360@(0,220)，MangoPi R3 480x272 上是 362x272@(59,0)。 |
| `display_test scale 320 240` | 与默认 `scale` 相同，显式指定源尺寸。 |
| `display_test scale <w> <h>` | 同一测试图按源尺寸生成；目标矩形保持宽高比并居中。 |
| `display_test scale yuyv 320 240` | 几何和颜色同 RGB565，走 DEFE 硬件 YUV CSC；4:2:2 会让 1 像素白网格略浅/略细，彩条色边最多偏移 1 个源像素。 |
| `display_test scale <panel_w> <panel_h>` | 源尺寸等于当前面板：RGB565 framebuffer 下走 1:1 零拷贝；RGB888 framebuffer（例如 Nano）下 RGB565 源仍走 DEFE，因为源格式不是图层格式。 |
| `display_test partial` | 从左上角开始写 64x64 红色方块，按阶梯向右下排列；超出面板高度时停止。 |
| `display_test solid f800` | 全屏填充指定 RGB565 颜色（示例 `f800` 为红色）。 |
| `display_test color 255 128 0` | 全屏填充指定 RGB 颜色（示例为橙色）。 |
| `display_test brightness 128` | 不改画面；调整背光亮度（仅软件背光板，MangoPi R3 背光硬件常亮）。 |
| `display_test blank on` | 消隐显示；背光关闭（如果由软件控制）。 |
| `display_test blank off` | 恢复显示和消隐前的最新帧。 |
| `display_test stress 5000` | 5 秒内连续整帧刷新红/绿/蓝/白，屏幕快速变色。 |
| `display_test read` | 不改画面；读取左上角 2x2 像素并打印当前格式的像素值。 |
| `display_test clear` | 全屏黑色。 |

## 说明

- 帧缓冲尺寸由 `chosen { zephyr,display }` 节点的 `width`/`height` 生成，
  不写死面板分辨率。
- Evlers Reel：480×800 RGB565；屏和背光是整机的一部分，display 节点在
  板级 DTS；面板控制设备在 `POST_KERNEL` 自行初始化，display 节点不引用
  panel；背光使用 PWM1/PE6，初始化时显示消隐，`display_test blank off`
  恢复。
- MangoPi R3：`boards/mangopi_r3_f1c200s.overlay` 提供 480×272 RGB565
  面板时序和 `chosen zephyr,display`；板级 DTS 只保留 `lcd_rgb565_pins`/
  `lcd_rgb888_pins`。背光 EN 由硬件上拉到 VCC3V3 常亮，display 节点没有
  `backlight` phandle，启动即显示彩条。
- Lichee Nano：`boards/lichee_nano_f1c100s.overlay` 提供 480×272 RGB666
  面板时序、`panel-format = "rgb666"`、`framebuffer-format = "rgb888"` 和
  DDMA 4；板级 DTS 只保留 `lcd_rgb666_pins`/`lcd_rgb888_pins`（PD0..PD17
  数据、PD18..PD21 时序）。DEBE 使用 RGB888 图层，TCON 做 8→6 dither；
  该配置已在 Nano 上验证。面板时序和极性按实际屏调整。
- `framebuffer-format` 由示例 overlay 选择：Nano 为 `rgb888`，R3/Reel
  为 `rgb565`；`bars/solid/color/partial/stress/read` 按当前格式生成或读取。
- `display_test scale` 的源始终是 RGB565/YUYV，和 `framebuffer-format`
  无关；源尺寸等于面板时是否走 1:1 取决于当前图层格式。
- `rgb-order = "rgb" | "bgr"` 对应 DEBE LAYER0 ATTR1 bit2 的 B/R 交换，
  同时作用于 1:1 图层和 DEFE 的 XRGB8888 图层，默认 `rgb`。Zephyr
  `PIXEL_FORMAT_RGB_888` 在 little-endian 上是 B,G,R 内存顺序，默认
  `rgb` 就能正确显示；只有面板需要相反顺序时才设 `bgr`。
- `panel-format = "rgb888"` 需要 PD0..PD17 加 PE0..PE5 全部 24 根数据线。
  R3 的 `mangopi_r3_rgb888_24bit.overlay` 会启用该路由并关闭 i2c0（触摸/
  摄像头）；Nano 的 `lichee_nano_rgb888_24bit.overlay` 会关闭 uart0（PE0/
  PE1）并把 console 移到 UART1（PA2 RX/PA3 TX，默认不接线）。Nano 的
  18-bit 接口只采样 D2..D23，额外六根 PE 线不影响可见颜色；只有屏确实
  接出 PE0..PE5 时才是真实 24-bit 输出。24-bit 测试时不要在 PE0 上接
  UART 适配器 TX，否则会和 LCD_D0 输出冲突。
- `display_test scale` 的源尺寸范围 16..2048，面积不能超过面板像素数；
  目标矩形保持源宽高比并居中。源尺寸等于面板且为 RGB565 时走 1:1 零拷贝。
- `display_test scale` 会打印实际源/目标矩形和 `fe_frames`/`conversions`/
  `errors`；RGB565 路径 `conversions` 增加，YUYV 路径不增加，可用来确认
  实际走的是哪条路径。
- RGB565 路径需要 `CONFIG_HEAP_MEM_POOL_SIZE`（本示例 2 MiB）把源帧展开成
  XRGB8888；显示处于消隐时先执行 `display_test blank off`。
- 其它写帧命令会自动停止 DEFE 并回到 1:1 DEBE 扫描。
