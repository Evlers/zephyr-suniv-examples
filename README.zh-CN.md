# zephyr-suniv-examples

[English](README.md) | 简体中文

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
│   ├── counter/                # timer1/timer2 counter
│   ├── lradc/                 # 6-bit LRADC 采样
│   ├── pwm/                    # Evlers Reel 背光 PWM
│   ├── display/                # RGB 显示 / DEBE / TCON
│   ├── usb_cdc_acm/            # USB OTG device CDC ACM 回环
│   ├── usb_msc/                # USB OTG device MSC（RAM disk）
│   ├── usb_hid/                # USB OTG device 自定义 HID 报告
│   └── usb_host_msc/           # USB Host 只读 MSC（U 盘）+ FAT
└── applications/
    ├── minimal/                # 最小系统、console、shell、reboot
    ├── littlefs/               # SPI NOR 上的 LittleFS
    └── audio/                  # 音乐播放 + 麦克风到扬声器回环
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
| `drivers/lradc` | 6-bit LRADC 单通道采样、ADC shell |
| `drivers/pwm` | suniv 两通道 PWM、Evlers Reel PE6 背光、安全关闭 |
| `drivers/display` | DEBE/TCON0 RGB、P0397BR009（ST7701S）、VSYNC 双缓冲、彩条 |
| `drivers/usb_cdc_acm` | USB device 模式、MUSB UDC/PHY、CDC ACM 回环、HS/FS；已上板验证 |
| `drivers/usb_msc` | USB device MSC、专用 4 MiB RAM disk、裸块 fill/CRC/verify |
| `drivers/usb_hid` | USB device 自定义 HID、64 字节 input/output/feature 报告 |
| `drivers/usb_host_msc` | USB Host 模式、只读 MSC (BOT/SCSI)、FAT16/FAT32 目录与文件 CRC |
| `applications/minimal` | UART console、tick、INTC、MMU/cache、shell、reboot |
| `applications/littlefs` | LittleFS 挂载、读写、持久化 |
| `applications/audio` | 音乐播放 DMA、麦克风到扬声器双向 DMA 回环 |

## 记录约定

- 显示/音频/PWM 示例面向 `evlers_reel` 板；实测结果已在 Evlers Reel 上验证；
  LVGL 后续单独做示例；
- 每个示例都有自己的 `src/main.c`，没有公共源码目录；
- 每个示例的测试方法、命令、串口记录和实测结果都写在该示例的
  `README.md`；
- 示例的 devicetree overlay 放在示例目录的 `boards/` 或根目录；
