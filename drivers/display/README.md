# display

RGB 显示示例。使用 Zephyr 标准 Display API，验证 DEBE 扫描、TCON0 时序、
面板初始化和 VSYNC 同步扫描；`display_test scale` 额外验证 DE1.0 前端
（DEFE）的缩放和 YUV CSC。本示例使用驱动保留的内部 framebuffer
（`CONFIG_DISPLAY_SUNIV_INTERNAL_FB=y`），默认再开启
`CONFIG_DISPLAY_SUNIV_DOUBLE_BUFFER`：两块内部 fb、提交在 VSYNC 切换，
`display_write()` 路径无撕裂；关闭后为单缓冲、延迟更低但有撕裂。

## 构建

```sh
# 普通显示（Evlers Reel，板级默认 RGB565 framebuffer）
west build -p always -b evlers_reel/f1c100s \
    -d build/evlers-reel-display \
    zephyr-suniv-examples/drivers/display

# Evlers Reel，ARGB8888 framebuffer（逐像素 alpha 测试）
west build -p always -b evlers_reel/f1c100s \
    -d build/evlers-reel-display-argb \
    zephyr-suniv-examples/drivers/display -- \
    -DEXTRA_DTC_OVERLAY_FILE=$PWD/zephyr-suniv-examples/drivers/display/boards/evlers_reel_argb8888.overlay

# MangoPi R3，480x272 免初始化 RGB565 面板
west build -p always -b mangopi_r3/f1c200s \
    -d build/display-r3 \
    zephyr-suniv-examples/drivers/display

# Lichee Nano，480x272 RGB666 面板
west build -p always -b lichee_nano/f1c100s \
    -d build/lichee-nano-display \
    zephyr-suniv-examples/drivers/display

# Lichee Nano，24-bit RGB888 路由测试（关闭 uart0，console 移到 UART1）
west build -p always -b lichee_nano/f1c100s \
    -d build/lichee-nano-display-rgb888-24bit \
    zephyr-suniv-examples/drivers/display -- \
    -DEXTRA_DTC_OVERLAY_FILE=$PWD/zephyr-suniv-examples/drivers/display/boards/lichee_nano_rgb888_24bit.overlay

# 显示 + SPI NOR DMA 并发
west build -p always -b evlers_reel/f1c100s \
    -d build/evlers-reel-display-spi-dma \
    zephyr-suniv-examples/drivers/display -- \
    -DEXTRA_CONF_FILE=display-spi-dma.conf

# MangoPi R3，24-bit RGB888 路由（build-only，见下方说明）
west build -p always -b mangopi_r3/f1c200s \
    -d build/display-r3-rgb888-24bit \
    zephyr-suniv-examples/drivers/display -- \
    -DEXTRA_DTC_OVERLAY_FILE=$PWD/zephyr-suniv-examples/drivers/display/boards/mangopi_r3_rgb888_24bit.overlay
```

R3/Nano 的面板时序、`panel-format`/`framebuffer-format` 和
`chosen zephyr,display` 由示例自带的 `boards/<board>_<qualifier>.overlay`
提供，构建时自动应用；适配仓库的板级 DTS 只保留 LCD 连接器的引脚组。

## 扩展功能

- **32 位帧缓冲**：Evlers Reel 板级默认 `framebuffer-format = "rgb565"`；
  应用 `boards/evlers_reel_argb8888.overlay` 改为 `"argb8888"` 后 DEBE
  LAYER0 使用 FBF `0xa`。面板总线仍是 RGB565，由 TCON 降位。480×800 每行
  1920 字节，内部 framebuffer 共 1,536,000 字节。
- **逐像素 alpha**：ARGB8888 的 A 字节由 DEBE Alpha Blender 使用；
  `display_test alpha` 写 5 条 A=00/40/80/c0/ff 的竖条。
- **整层 alpha**：驱动扩展 `suniv_display_set_global_alpha(dev, enable, alpha)` /
  `suniv_display_get_global_alpha(dev, &alpha)` 控制 LAYER0 的
  ATTR0[31:24]/bit0；plane 的整层 alpha 用 `suniv_display_plane_configure()`
  的 `alpha_enable/global_alpha`。`display_test global_alpha [0..255|off]`
  是对应 LAYER0 的命令。
  显示 blanked 时只保存状态，`blanking_off` 时写入并生效。
- **多层 plane**：驱动扩展 `suniv_display_plane_configure(dev, 1..3, &cfg)`
  配置 LAYER1..3 的位置、尺寸、stride、格式、整层 alpha 和 priority。
  plane 使用 pipe 1，LAYER0 使用 pipe 0；`display_test overlay` 系列命令
  演示单层、多层、优先级、格式和 padding stride。所有 plane 共用 pipe 1，
  每坐标最多两个 pipe 进入 Alpha Blender。

## 命令

```text
display_test info
display_test stats
display_test bars
display_test gradient
display_test dither [on|off]
display_test scale [rgb565|yuyv|nv12|i420|tiled|nv16t] [width height] [layer N]
display_test scale_stop
display_test wb [rgb565|yuyv|nv12|i420|tiled|nv16t] [src_w src_h [dst_w dst_h]]
display_test wb 160 120 480 360
display_test wb nv12 160 120
display_test wb nv16t 160 120 480 360
display_test wb 201 101
display_test partial
display_test solid f800
display_test color 255 128 0
display_test alpha
display_test global_alpha 128
display_test global_alpha off
display_test overlay on 1
display_test overlay multi
display_test overlay priority
display_test overlay rgb565
display_test overlay rgb888
display_test overlay xrgb8888
display_test overlay stride
display_test overlay off all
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
| `display_test scale nv12 320 240` | 半平面 YUV420（Y 平面 + interleaved UV）源，走 DEFE 的 UV combined 输入 + 硬件 CSC/缩放；色度 2x2 平均，网格和彩条边缘比 YUYV 略软。 |
| `display_test scale i420 320 240` | 三平面 YUV420（Y/U/V 独立平面）源，走 DEFE 的 planar 输入 + 硬件 CSC/缩放。 |
| `display_test scale tiled 480 800` | MB32 tiled NV12 源（32x32 亮度 tile、32x64 色度 tile，和 VE 解码输出布局一致），走 DEFE 的 MB32 UV combined 输入；用于验证 VE 解码输出可直接送显示。 |
| `display_test scale tiled 200 100` | 非 32 对齐尺寸的 MB32 tiled 源：tile padding 填充黑/中性色，DEFE 通过 TB_OFF 的 X1 偏移裁到可见 200x100 区域。 |
| `display_test scale nv16t 160 120` | MB32 tiled NV16（4:2:2，32x32 亮度 tile、32x32 亮度坐标色度 tile）源，走 DEFE 的 MB32 UV combined + YUV422 输入；对应 VE 解码 4:2:2/4:4:4 JPEG 的 NV16 输出布局。 |
| `display_test scale 320 240 layer 1` | 把 DEFE 输出送到 LAYER1 叠加层（pipe 1、priority 1、XRGB8888），LAYER0 继续扫描当前 framebuffer；用于验证 UI + 视频窗口的硬件合成。DEFE 同时只能接一个层。 |
| `display_test scale_stop` | 停止 DEFE 流并恢复目标层：LAYER0 回到 1:1 扫描，叠加层清掉 VDOEN 并关闭。 |
| `display_test wb [rgb565\|yuyv\|nv12\|i420\|tiled\|nv16t] [src_w src_h [dst_w dst_h]]` | 不改变屏幕；按指定源格式（默认 RGB565）生成彩条/网格测试图（默认 160x120，可自定义源和目标尺寸），经 DEFE 独立写回转为 ARGB8888 到内存。检查颜色、行距、边界哨兵和尾部 padding，并打印耗时与 `writebacks/wb_errors`；RGB565 源在等尺寸写回时还会检查 32x32 网格点。有 DEFE 直显流在运行时返回 `-EBUSY`（-16）且不影响在播画面。 |
| `display_test scale <panel_w> <panel_h>` | 源尺寸等于当前面板：RGB565 framebuffer 下走 1:1 零拷贝；RGB888 framebuffer（例如 Nano）下 RGB565 源仍走 DEFE，因为源格式不是图层格式。 |
| `display_test partial` | 从左上角开始写 64x64 红色方块，按阶梯向右下排列；超出面板高度时停止。 |
| `display_test solid f800` | 全屏填充指定 RGB565 颜色（示例 `f800` 为红色）。 |
| `display_test color 255 128 0` | 全屏填充指定 RGB 颜色（示例为橙色）。 |
| `display_test alpha` | 5 条 `RGB(255,0,0)` 竖条，A=00/40/80/c0/ff；串口逐条读回帧缓冲。 |
| `display_test global_alpha [0..255\|off]` | 设置 DEBE LAYER0 整层 alpha；255 不透明，128 半透明，0 只剩 backcolor，`off` 关闭。设置前自动 unblank；无参数打印当前状态。 |
| `display_test overlay on\|off [1..3\|all]` | 在 LAYER0 彩条上叠加单个 LAYER：200x200 ARGB8888 黑色块，A 从左到右 0→255。缺省 plane 1；`off all` 关闭 1..3。 |
| `display_test overlay multi` | LAYER1 至 3 显示三块黑色透明渐变，按面板尺寸排列在左上、右上和底部中央，优先级依次为 1、2、3。 |
| `display_test overlay priority` | 两个黑色图层在面板中心附近重叠。LAYER1 为 A=255、优先级 1，LAYER2 为 A=64、优先级 2。重叠区域由 LAYER2 覆盖。 |
| `display_test overlay rgb565` | LAYER1 扫描 RGB565 帧缓冲：200x200 黑底白色边框，plane 整层 alpha=128；用于 2 字节 plane 格式和 plane global alpha。 |
| `display_test overlay rgb888` | LAYER1 使用 3 字节 RGB888 缓冲：200x200 黑底白边；验证 RGB888 plane 格式。 |
| `display_test overlay xrgb8888` | LAYER1 使用 4 字节 XRGB8888 缓冲：200x200 白底黑边，X 字节为 0；验证 XRGB8888 plane 格式。 |
| `display_test overlay stride` | LAYER1 使用 RGB565 缓冲，stride=240、可见宽=200，padding 填红色；用于验证 stride 寄存器。 |
| `display_test brightness 128` | 不改画面；调整背光亮度（仅软件背光板，MangoPi R3 背光硬件常亮）。 |
| `display_test blank on` | 消隐显示；背光关闭（如果由软件控制）。 |
| `display_test blank off` | 恢复显示和消隐前的最新帧。 |
| `display_test stress 5000` | 5 秒内连续整帧刷新红/绿/蓝/白，屏幕快速变色。 |
| `display_test read` | 不改画面；读取左上角 2x2 像素并打印当前格式的像素值。 |
| `display_test clear` | 全屏黑色。 |

## 说明

- 帧缓冲尺寸由 `chosen { zephyr,display }` 节点的 `width`/`height` 生成，
  不写死面板分辨率。
- Evlers Reel：480×800，默认 RGB565 framebuffer（与面板总线一致）+ RGB565
  面板，ARGB8888 通过 `boards/evlers_reel_argb8888.overlay` 切换；屏和背光是
  整机的一部分，display 节点在板级 DTS；面板控制设备在 `POST_KERNEL`
  自行初始化，display 节点不引用 panel；背光使用 PWM1/PE6，初始化时显示
  消隐，`display_test blank off` 恢复。
- MangoPi R3：`boards/mangopi_r3_f1c200s.overlay` 提供 480×272 RGB565
  面板时序和 `chosen zephyr,display`；板级 DTS 只保留 `lcd_rgb565_pins`/
  `lcd_rgb888_pins`。背光 EN 由硬件上拉到 VCC3V3 常亮，display 节点没有
  `backlight` phandle，启动即显示彩条。
- Lichee Nano：`boards/lichee_nano_f1c100s.overlay` 提供 480×272 RGB666
  面板时序、`panel-format = "rgb666"`、`framebuffer-format = "rgb888"` 和
  DDMA 4；板级 DTS 只保留 `lcd_rgb666_pins`/`lcd_rgb888_pins`（PD0..PD17
  数据、PD18..PD21 时序）。DEBE 使用 RGB888 图层，TCON 做 8→6 dither；
  面板时序和极性按实际屏调整。
- `framebuffer-format` 由板级 DTS 或示例 overlay 选择：Nano 为 `rgb888`，
  R3/Reel 默认 `rgb565`，Reel 的 ARGB8888 用
  `boards/evlers_reel_argb8888.overlay`；`bars/solid/color/partial/stress/read`
  按当前格式生成或读取。
- `display_test scale` 和 `display_test wb` 的源格式由可选格式参数选择
  （默认 RGB565，也支持 `yuyv`/`nv12`/`i420`/`tiled`/`nv16t`），和
  `framebuffer-format` 无关；`scale` 的源尺寸等于面板时是否走 1:1 取决于
  当前图层格式和源格式（只有 RGB565 有 1:1 路径）。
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
  目标矩形保持源宽高比并居中。第 0 层和源均为 RGB565、源尺寸等于面板且
  行距为宽度的两倍时走 1:1 零拷贝。
- `scale` 的 `layer N` 选择 DEFE 输出层：N=0（默认）替换 LAYER0 的 SDRAM
  源；N=1..3 作为叠加层合成在 LAYER0 之上。DEFE 同时只能接一个层，用
  `display_test scale_stop` 停止；layer 0 下执行其它显示命令会自动回到 1:1。
- `display_test scale` 会打印实际源/目标矩形和 `fe_frames`/`conversions`/
  `errors`；只有 RGB565 路径走 CPU 展开，`conversions` 增加，YUV 路径
  （YUYV/NV12/I420/tiled/nv16t）不增加，可用来确认实际走的是哪条路径。
- NV12/I420 源要求宽高为偶数；RGB565 紧密排列、源尺寸等于面板且走 layer 0 时是
  1:1 零拷贝，其余源格式都经 DEFE 缩放/转换（SCAL 系数表按亮度缩放比例
  选择，色度通道复用同一组 4-tap 系数）。
- MB32 tiled NV12 布局：亮度按 32x32 像素 tile 排列，色度按 32x64 亮度
  像素（16x32 色度采样，每行 32 字节 U/V 交替）tile 排列，tile 内线性、
  tile 间先左到右再上到下；`stride` 是 tile 行 pitch `ALIGN(width, 32)`，
  亮度平面占 `stride * ALIGN(height, 32)` 字节，色度平面占
  `stride * ALIGN(ALIGN(height, 32), 64) / 2` 字节。
- MB32 tiled NV16 布局：亮度相同；色度按 32x32 亮度像素 tile 排列（16x32
  色度采样，即 32 字节/行 × 32 行），tile 数按 `ALIGN(height, 32)` 计算，
  色度平面占 `stride * ALIGN(height, 32)` 字节。
- RGB565 缩放或带行填充的输入会展开到 XRGB8888。转换槽按需分配，每槽
  `width * height * 4` 字节，连续提交最多使用两槽。示例堆配置为 4 MiB。
  只有完整帧提交并锁存后，普通写帧才会停止第 0 层视频。叠加层视频独立保留。
- `struct suniv_display_frame.color_range` 同时控制 DEFE 直显和写回。
  示例的 YUV 彩条使用默认 `SUNIV_DISPLAY_RANGE_LIMITED`，对应 BT.601
  视频限幅。JPEG 和 MJPEG 输入使用 `SUNIV_DISPLAY_RANGE_FULL`。
  RGB 输入绕过 CSC。消隐时先执行 `display_test blank off`。
- `display_test wb` 支持与 `scale` 相同的源格式；YUV/tiled 源按对应色度
  子采样和 tiled 布局生成测试图，可用于验证 VE 解码输出经 DEFE 写回的
  布局与颜色。
- `display_test wb` 对应驱动扩展 `suniv_display_writeback_scaled(dev, &frame,
  dst_w, dst_h, dst, dst_len)`：DEFE 写回输出是紧密排列的 32 位 ARGB8888
  （字值 0xAARRGGBB，小端内存字节 B,G,R,A，A=0xff；行距 = `dst_w * 4`），
  目标缓冲区需 32 字节对齐，大小至少
  `ROUND_UP(dst_w * dst_h * 4, 32) + 32`（DEFE 可能写入最后一个像素后的
  突发 padding，最多 16 字节实测；该 32 字节 padding 内容未定义）。驱动负责
  源平面和目标缓冲区的 cache clean/invalidate，完成后 CPU 可直接读取。
  示例在目标区（含填充）前后各放置 32 字节哨兵，写回前清理哨兵缓存，检查前
  使缓存行失效。填充变化只计入 `pad_written`。哨兵损坏返回 `-EOVERFLOW`，
  目标区（含填充）不能和任一源平面重叠。`coverage=8/8` 表示采样覆盖全部彩条，
  覆盖不足返回 `-ENODATA`，颜色或网格校验失败返回 `-EILSEQ`，可用 `retval` 查看命令返回值。
  写回与直显共用 DEFE，若 `suniv_display_present_scaled()` 的播放在途则返回
  `-EBUSY` 并保留在播画面；写回不修改 DEBE/TCON，屏幕保持当前画面。超时
  （`CONFIG_DISPLAY_SUNIV_FE_WB_TIMEOUT_MS`，默认 100 ms）返回 `-ETIMEDOUT`
  并复位停止前端，之后可继续调用。
