# display — RGB 显示

使用 `display_test` 查看彩条、调整背光、叠加图层，或用 DEFE 缩放和写回图像。

| 板卡 | 默认面板 | 注意事项 |
|---|---|---|
| Evlers Reel | 480×800 RGB565 | PWM 背光。消隐时执行 `display_test blank off` |
| MangoPi R3 | 480×272 RGB565 | 背光硬件常亮，不能调光 |
| Lichee Nano | 480×272 RGB666 | 使用 RGB888 帧缓冲，输出时降到 18 位 |

## 构建

```sh
# 普通显示（Evlers Reel，板级默认 RGB565 framebuffer）
west build -p always -b evlers_reel/f1c100s \
    -d build/evlers-reel-display \
    zephyr-suniv-examples/drivers/display

# MangoPi R3，480x272 免初始化 RGB565 面板
west build -p always -b mangopi_r3/f1c200s \
    -d build/display-r3 \
    zephyr-suniv-examples/drivers/display

# Lichee Nano，480x272 RGB666 面板
west build -p always -b lichee_nano/f1c100s \
    -d build/lichee-nano-display \
    zephyr-suniv-examples/drivers/display
```

### 可选配置

在相应板卡的构建命令末尾加 `--` 和所需参数。更换面板时同步调整 `boards/` 中的时序和极性。

| 用途 | 构建参数 |
|---|---|
| Reel 逐像素透明度 | `-DEXTRA_DTC_OVERLAY_FILE=boards/evlers_reel_argb8888.overlay` |
| Reel 显示与 SPI NOR DMA 并发 | `-DEXTRA_CONF_FILE=display-spi-dma.conf` |
| R3 24 位路由，仅构建 | `-DEXTRA_DTC_OVERLAY_FILE=boards/mangopi_r3_rgb888_24bit.overlay` |
| Nano 24 位路由 | `-DEXTRA_DTC_OVERLAY_FILE=boards/lichee_nano_rgb888_24bit.overlay` |

**24 位路由另占 PE0–PE5。** R3 会关闭 I²C0，Nano 会关闭 UART0 并将控制台移到
UART1（PA2 RX、PA3 TX）。Nano 上要断开接到 PE0 的串口 TX，避免与 LCD 数据线冲突。
只有面板接齐 24 根数据线才能显示完整 RGB888。单独启用 ARGB8888 帧缓冲不会改变总线位宽。

## 常用命令

```text
display_test info
display_test blank off
display_test bars
display_test gradient
display_test partial
display_test brightness 128
display_test stats
```

下表中的命令均加 `display_test` 前缀。

| 命令 | 用途 |
|---|---|
| `solid f800` / `color 255 128 0` | 分别使用 RGB565 值或 RGB 分量填充画面 |
| `read` / `clear` | 读取左上角 2×2 像素或清屏 |
| `blank on` / `blank off` | 消隐或恢复显示 |
| `dither [on\|off]` | 查询或切换输出抖动 |
| `alpha` | 显示五级透明度，需要 ARGB8888 帧缓冲 |
| `global_alpha [0..255\|off]` | 设置或关闭底层整体透明度，255 为不透明 |
| `overlay on 1` / `overlay off all` | 打开图层 1 或关闭全部叠加层 |
| `overlay multi` / `overlay priority` | 显示多层叠加或比较重叠区域的优先级 |
| `overlay rgb565` / `overlay rgb888` / `overlay xrgb8888` / `overlay stride` | 切换叠加层格式或演示行填充 |
| `stress 5000` | 连续刷新纯色画面 5 秒 |

## 缩放与写回

```text
display_test scale [rgb565|yuyv|nv12|i420|tiled|nv16t] [width height] [layer N]
display_test scale nv12 320 240 layer 1
display_test scale_stop
display_test wb [rgb565|yuyv|nv12|i420|tiled|nv16t] [src_w src_h [dst_w dst_h]]
display_test wb nv16t 160 120 480 360
```

- `scale` 等比缩放并居中。源宽高各为 16–2048，面积不能超过面板像素数。
  NV12 和 I420 宽高须为偶数。`tiled` 和 `nv16t` 分别对应 MB32 NV12 和 NV16。
- 默认使用第 0 层，`layer 1` 到 `layer 3` 可叠加到底图上。DEFE 同时只能服务一层。
  遇到 `-EBUSY` 时先运行 `display_test scale_stop`。
- `wb` 将结果写入内存，不改变面板画面。用 `retval` 查看结果。
  `-ENODATA` 表示采样没有覆盖全部彩条，`-EILSEQ` 表示颜色或网格不符，
  `-EOVERFLOW` 表示写回越界。
- YUV 彩条使用视频限幅。移植到 JPEG 时将 `frame.color_range` 设为
  `SUNIV_DISPLAY_RANGE_FULL`。自备写回缓冲时需 32 字节对齐，至少分配
  `ROUND_UP(dst_w * dst_h * 4, 32) + 32` 字节，并避开源图像内存。
