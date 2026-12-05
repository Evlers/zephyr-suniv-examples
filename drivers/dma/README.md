# dma

suniv DMA 控制器 smoke test：用 NDMA 通道 0 和 DDMA 通道 4 做 SDRAM→SDRAM
拷贝、多块 scatter-gather、超通道上限的单块自动拆分，验证寄存器配置、DRQ、
全完成中断和回调。

## 硬件/驱动

- DMA 基址 `0x01c02000`，8 个通道：
  - 通道 0–3：NDMA，寄存器 `0x100 + n * 0x20`
  - 通道 4–7：DDMA，寄存器 `0x300 + (n-4) * 0x20`
- CCU bus gate `CLK_BUS_DMA`，reset `RST_BUS_DMA`；IRQ 18；
- 驱动：`dma_suniv`，DT 节点 `dma-controller@1c02000`；
- 无硬件 LLI；驱动接收标准 Zephyr `dma_config.block_count/head_block`
  块链表，复制到每通道内部存储，并在完成中断里逐块重装寄存器。单块超过
  通道上限（NDMA 128 KiB / DDMA 16 MiB）时自动拆成连续子块；
  `CONFIG_DMA_SUNIV_MAX_BLOCKS` 默认 16，是单个 transfer 的内部块上限；
- 支持 `MEMORY_TO_MEMORY`、`MEMORY_TO_PERIPHERAL`、`PERIPHERAL_TO_MEMORY`；
  burst 只编码 1 或 4 beats（8 被拒绝）；cyclic 仍未实现；
- NDMA 的 SDRAM DRQ 是 `0x11`，DDMA 的 SDRAM DRQ 是 `0x01`；外设侧用
  DT `dma_slot`（SPI0 RX/TX = `0x04`，走 NDMA）；
- DDMA channel 3 的 INCR8/MEM_SET 特殊模式未使用。

NDMA `CFG` 与旧的 A10 布局不同：LOADING 31、
BUSY 30、CONT 29、WAIT_STATE 28:26、DST width 25:24、DST burst 23、
DST mode 22:21、DST DRQ 20:16、REMAIN 15、SRC width 9:8、SRC burst 7、
SRC mode 6:5、SRC DRQ 4:0。按 A10 位域写会导致 DRQ/宽度错位。

DDMA `CFG` 的 0:25 位与 NDMA 相同，但 26:31 是 DST_INC8(26)、
reserved(27)、MEM_SET(28)、CONT(29)、BUSY(30)、LOADING(31)，没有
NDMA 的 WAIT_STATE 字段。

## 构建

```sh
west build -b evlers_reel/f1c100s \
    -d zephyr-suniv-examples/build/evlers-reel-dma \
    zephyr-suniv-examples/drivers/dma
```

## 实测结果（2026-11-30）

完整串口记录：下方[串口记录](#串口记录)。

```text
dma_copy 256 0    → DMA copy OK: 256 bytes, channel 0
dma_copy 1024 0   → DMA copy OK: 1024 bytes, channel 0
dma_copy 200000 0 → DMA copy OK: 200000 bytes, channel 0
dma_copy 200000 4 → DMA copy OK: 200000 bytes, channel 4
dma_sg 0          → DMA SG OK: 4 blocks x 1024 bytes, channel 0
dma_sg 4          → DMA SG OK: 4 blocks x 1024 bytes, channel 4
```

说明 NDMA 通道 0/DDMA 通道 4、两种 SDRAM DRQ、block list 软件链、
超 128 KiB 自动拆分、IRQ 18 完成回调和数据校验均正常。
2026-12-03 在 Evlers Reel（F1C100S，32 MiB，FEL RAM）
复测：`dma_copy 200000 0/4`、`dma_sg 0/4` 均通过。验证范围：M2M 由
NDMA/DDMA 验证；P2M 和 M2P 由 SPI0 RX/TX-only DMA 在 NDMA 上验证。DDMA
的外设方向代码已实现，但目前没有 DDMA peripheral consumer；DDMA channel 3
的 INCR8/MEM_SET 未用。SPI0 RX/TX DMA 由 `CONFIG_SPI_SUNIV_DMA` 在 SPI
驱动中接入；SPI NOR/LittleFS 的 DMA 回归见
[`../spi_nor/README.md`](../spi_nor/README.md) 和
[`../../applications/littlefs/README.md`](../../applications/littlefs/README.md)。

## 串口记录

<details>
<summary>serial-test.txt</summary>

```text
*** Booting Zephyr OS build v4.5.0 ***
Hello F1C200s / MangoPi R3 from Zephyr (mangopi_r3/f1c200s)

dma_copy 256 0
DMA copy OK: 256 bytes, channel 0
dma_copy 1024 0
DMA copy OK: 1024 bytes, channel 0
dma_copy 200000 0
DMA copy OK: 200000 bytes, channel 0
dma_copy 200000 4
DMA copy OK: 200000 bytes, channel 4
dma_sg 0
DMA SG OK: 4 blocks x 1024 bytes, channel 0
dma_sg 4
DMA SG OK: 4 blocks x 1024 bytes, channel 4
```

</details>
