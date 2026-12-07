# spi_nor

SPI0 NOR 示例：`spi_suniv`（Zephyr `spi_context`）+ Zephyr `jedec,spi-nor` +
运行时 SFDP，提供 `flash`/`spi_id` shell 命令。

## 构建

```sh
west build -p always -b mangopi_r3/f1c200s \
    -d zephyr-suniv-examples/build/spi_nor \
    zephyr-suniv-examples/drivers/spi_nor
```

## 命令

```text
device list
spi_id
flash page_info flash0 0
flash read flash0 0 16
flash write flash0 0 0xdeadbeef
flash read flash0 0 16
flash erase flash0 0
spi_tx_test 578
spi_tx_test 8192
spi_duplex_test 1024
spi_duplex_test 8192
```

## 说明

- SPI0：PC0=CLK、PC1=CS0、PC2=MISO、PC3=MOSI，复用功能 2，50 MHz；
- Flash：Winbond W25Q128，JEDEC `EF 40 18`，16 MiB，SFDP；
- `flash write`/`flash erase` 会修改 NOR。测试第 0 页后请擦回空白，避免影响
  `0x0` 启动区复位进 FEL。
- `spi_tx_test` 验证 TX-only DMA，`spi_duplex_test` 验证等长全双工 DMA。
