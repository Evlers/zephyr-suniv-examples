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
├── common/                     # 显示写回哨兵、FAT/USB 媒体卷和视频公共辅助
├── patches/                    # 示例使用的 Zephyr 补丁系列
├── drivers/                    # 驱动示例（见下方“示例”）
└── applications/               # 应用示例（见下方“示例”）
```

## 补丁

esp-hosted 示例需要先在 Zephyr 检出上应用 esp-hosted-mcu 补丁系列。
USB HID 示例使用 `usbd_hid` 补丁，避免接口关闭时重新提交已取消的 OUT 传输；
USB MSC 示例使用 `usbd_msc` 补丁处理定长 INQUIRY 字段。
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
| `drivers/watchdog` | 通过 `wdt_test` 启动、喂狗、关闭并验证超时复位 |
| `drivers/display` | DEBE/TCON0 RGB、P0397BR009（ST7701S）、VSYNC 双缓冲、彩条 |
| `drivers/audio` | 内部 codec 内置旋律播放 DMA、麦克风到扬声器双向 DMA 回环驱动测试 |
| `drivers/video` | Evlers Reel / MangoPi R3 / Lichee Nano 上的 VE JPEG/MJPEG 与 MP4/AVC 驱动测试、DEFE 显示、可选 FAT/SD/USB 文件播放与 USB MSC 传输 |
| `drivers/usb_cdc_acm` | USB device 模式、MUSB UDC/PHY、CDC ACM 回环、HS/FS |
| `drivers/usb_msc` | USB device MSC、专用 4 MiB RAM disk、裸块 fill/CRC/verify |
| `drivers/usb_hid` | USB device 自定义 HID、64 字节 input/output/feature 报告 |
| `drivers/usb_host_msc` | USB Host 模式、只读 MSC (BOT/SCSI)、FAT16/FAT32 目录与文件 CRC |
| `applications/minimal` | UART console、tick、INTC、MMU/cache、shell、reboot |
| `applications/littlefs` | LittleFS 挂载、读写、持久化 |
| `applications/audio` | `/SD:` 或 `/USB:` 上的 WAV（PCM/Float）和 MP3 播放、`fs` shell、USB MSC 写入 TF |
| [`applications/video`](applications/video/README.md) | `video play` 命令行播放 MP4 AVC/AAC，支持音频主时钟同步、暂停、恢复、定位和 USB MSC 传输 |
| [`applications/lvgl`](applications/lvgl/README.md) | Evlers Reel / MangoPi R3 / Lichee Nano 上的 LVGL v9 官方 demo，DIRECT 直扫、双/三缓冲、GT911 触摸 |
| [`applications/reel_diagnostics`](applications/reel_diagnostics/README.md) | Evlers Reel 硬件诊断：480x800 LVGL 触控界面和 `reel` 串口命令（显示/触摸/音频/NOR/TF/PMIC/TWI/DMA/GPIO） |
| `applications/esp-hosted` | Evlers Reel / MangoPi R3 / Lichee Nano 的 esp-hosted-mcu Wi-Fi（SPI1，ESP32-C3/C6/C5）、板级接线、band/5 GHz（C5） |
