# spi_nor

通过 SPI0 读取 NOR 的 JEDEC ID、容量和数据。R3 使用 PC0–PC3（CLK、CS0、MISO、MOSI）。

## 构建

```sh
west build -p always -b mangopi_r3/f1c200s \
    -d build/spi_nor \
    zephyr-suniv-examples/drivers/spi_nor
```

## 命令

**NOR 起始地址 `0x0` 可能存有引导程序。** 仅在确认可擦写的空闲分区使用
`flash write` 和 `flash erase`。下面的命令只读。

```text
spi_id
flash page_info flash0 0
flash read flash0 0 16
spi_tx_test 8192
spi_duplex_test 8192
```

`spi_tx_test` 和 `spi_duplex_test` 分别演示仅发送和全双工 DMA，均使用 NOR 读指令。
