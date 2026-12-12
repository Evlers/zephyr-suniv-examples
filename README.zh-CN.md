# zephyr-suniv-examples

[English](README.md) | 简体中文

Allwinner suniv 系列（F1C100s / F1C200s）的驱动示例和应用示例。

本仓库包含示例源码、共享辅助代码、配置、Zephyr 补丁系列和说明。

本仓库是 [suniv Zephyr 工作区](https://github.com/Evlers/suniv-zephyr-meta)
中的 `zephyr-suniv-examples` west project。工作区仓库提供 west manifest、
环境设置以及完整的构建和烧录流程。示例都在工作区根目录构建，构建目录位于
工作区根目录的 `build/<name>`，不在本仓库内。

## 目录

```text
zephyr-suniv-examples/
├── common/                     # 共享喂狗模块
├── patches/                    # 示例使用的 Zephyr 补丁系列
├── drivers/
│   ├── spi_nor/                # SPI NOR + flash/spi_id
│   ├── dma/                    # NDMA/DDMA 内存拷贝、block list、SG
│   ├── gpio/                   # PA-PF GPIO、PE0 中断自测
│   ├── mmc/                    # SD/MMC 卡读写测试
│   ├── i2c/                    # TWI0 NS2009 IRQ/异步测试
│   ├── counter/                # timer1/timer2 counter
│   ├── lradc/                  # 6-bit LRADC 采样
│   ├── pwm/                    # Evlers Reel 背光 PWM
│   ├── display/                # RGB 显示 / DEBE / TCON
│   ├── usb_cdc_acm/            # USB OTG device CDC ACM 回环
│   ├── usb_msc/                # USB OTG device MSC（RAM disk）
│   ├── usb_hid/                # USB OTG device 自定义 HID 报告
│   └── usb_host_msc/           # USB Host 只读 MSC（U 盘）+ FAT
└── applications/
    ├── minimal/                # 最小系统、console、shell、reboot
    ├── littlefs/               # SPI NOR 上的 LittleFS
    ├── audio/                  # 音乐播放 + 麦克风到扬声器回环
    └── esp-hosted/             # ESP-Hosted-MCU Wi-Fi（SPI1）
```

## 看门狗

所有示例都启用 `CONFIG_WATCHDOG`，并通过 `common/app_watchdog.cmake` 链接
`common/app_watchdog.c`。共享喂狗模块在 `APPLICATION` 初始化时启动 `wdt0`
（10 s 超时），由系统 workqueue 每 1 s 检查一次，只有最近 3 s 内收到
`app_watchdog_ping()` 才喂狗：

- 空闲和 shell 类示例在初始化后调用 `app_watchdog_run()`，main 线程每秒
  ping 一次；
- LVGL 应用从 LVGL 定时器 ping。

应用卡死停止 ping 后，SoC 会在 10 s 内复位。唯一例外是
`drivers/watchdog`：它直接操作看门狗以测试驱动，故意不链接共享喂狗模块。

## 补丁

esp-hosted 示例需要先在 Zephyr 检出上应用 esp-hosted-mcu 补丁系列。
`west update` 后在工作区根目录执行：

```sh
python zephyr-suniv-examples/patches/apply.py zephyr
python zephyr-suniv-examples/patches/apply.py zephyr status
```

各系列和上游状态见 [patches/README.md](patches/README.md)。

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
| `drivers/usb_cdc_acm` | USB device 模式、MUSB UDC/PHY、CDC ACM 回环、HS/FS |
| `drivers/usb_msc` | USB device MSC、专用 4 MiB RAM disk、裸块 fill/CRC/verify |
| `drivers/usb_hid` | USB device 自定义 HID、64 字节 input/output/feature 报告 |
| `drivers/usb_host_msc` | USB Host 模式、只读 MSC (BOT/SCSI)、FAT16/FAT32 目录与文件 CRC |
| `applications/minimal` | UART console、tick、INTC、MMU/cache、shell、reboot |
| `applications/littlefs` | LittleFS 挂载、读写、持久化 |
| `applications/audio` | 音乐播放 DMA、麦克风到扬声器双向 DMA 回环 |
| `applications/esp-hosted` | Evlers Reel / MangoPi R3 / Lichee Nano 的 esp-hosted-mcu Wi-Fi（SPI1，ESP32-C3/C6/C5）、板级接线、band/5 GHz（C5） |
