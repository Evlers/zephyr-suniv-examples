# dma

suniv DMA 示例：用 NDMA 通道 0 和 DDMA 通道 4 做 SDRAM→SDRAM 拷贝、多块
scatter-gather 和超通道上限的单块自动拆分。

## 构建

```sh
west build -p always -b evlers_reel/f1c100s \
    -d zephyr-suniv-examples/build/evlers-reel-dma \
    zephyr-suniv-examples/drivers/dma
```

## 命令

```text
dma_copy 256 0
dma_copy 1024 0
dma_copy 200000 0
dma_copy 200000 4
dma_sg 0
dma_sg 4
```

## 说明

- 通道 0–3 是 NDMA，通道 4–7 是 DDMA。
- NDMA 单块上限 128 KiB，DDMA 单块上限 16 MiB；超限时驱动自动拆成连续子块。
- burst 只支持 1 或 4 beats；cyclic 传输尚未实现。
- NDMA 的 SDRAM DRQ 是 `0x11`，DDMA 是 `0x01`；SPI0 RX/TX 使用 NDMA 的
  `dma_slot = <4>`。
