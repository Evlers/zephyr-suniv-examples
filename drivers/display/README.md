# display

Evlers Reel RGB 显示示例。使用 Zephyr 标准 Display API，验证 DEBE 扫描、
TCON0 时序、面板初始化和 VSYNC 双缓冲换帧。

## 构建

```sh
# 普通显示
west build -p always -b evlers_reel/f1c100s \
    -d zephyr-suniv-examples/build/evlers-reel-display \
    zephyr-suniv-examples/drivers/display

# 显示 + SPI NOR DMA 并发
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

## 说明

- 面板是 Polcd P0397BR009-V5-CTP，480×800，RGB565；面板控制设备在
  `POST_KERNEL` 自行初始化，display 节点不引用 panel。
- 背光使用 PWM1/PE6，默认 1 kHz；亮度 0 保持背光关闭。
- 初始化时显示处于消隐状态；`display_test blank off` 恢复保存的亮度和最新
  帧。
- `display_test stats` 显示 frames/swaps/vsync 超时、DEBE load 超时和 DMA
  计数。
