# zephyr-suniv-examples

[English](README.md) | [简体中文](README.zh-CN.md)

Allwinner suniv 系列（F1C100s / F1C200s）的驱动示例和应用示例。

本仓库只包含示例源码、配置、说明和实测记录。

## 目录

```text
zephyr-suniv-examples/
├── drivers/
│   ├── spi_nor/                # SPI NOR + flash/spi_id
│   ├── dma/                    # NDMA/DDMA 内存拷贝、block list、SG
│   ├── gpio/                   # PA-PF GPIO、PE0 中断自测
│   ├── mmc/                    # SD/MMC 卡读写测试
│   ├── i2c/                    # TWI0 NS2009 IRQ/异步测试
│   └── counter/                # timer1/timer2 counter
└── applications/
    ├── minimal/                # 最小系统、console、shell、reboot
    └── littlefs/               # SPI NOR 上的 LittleFS
```

## 示例

| 路径 | 内容 |
| --- | --- |
| `drivers/spi_nor` | SPI NOR、`jedec,spi-nor`、SFDP、`flash`/`spi_id` shell |
| `drivers/dma` | NDMA/DDMA M2M、块链表、自动拆分、`dma_copy`/`dma_sg` |
| `drivers/gpio` | PA-PF GPIO、输出/输入/上下拉、PE0 边沿中断 |
| `drivers/mmc` | SD/MMC 初始化、多块/压力读、写回与恢复 |
| `drivers/i2c` | TWI0 中断 + 异步回调、NS2009 读取、重复 START、NACK 与恢复 |
| `drivers/counter` | timer1 只读 counter、timer2 alarm/periodic |
| `applications/minimal` | UART console、tick、INTC、MMU/cache、shell、reboot |
| `applications/littlefs` | LittleFS 挂载、读写、持久化 |

## 记录约定

- 每个示例都有自己的 `src/main.c`，没有公共源码目录；
- 每个示例的测试方法、命令、串口记录和实测结果都写在该示例的
  `README.md`；
- 示例的 devicetree overlay 放在示例目录的 `boards/` 或根目录；
