# zephyr-suniv-examples

[English](README.md) | 简体中文

Allwinner suniv（F1C100s / F1C200s）的 Zephyr 应用与驱动示例。
[工作区指南](https://github.com/Evlers/suniv-zephyr-meta)介绍环境准备和烧录方法。
从下表选择示例，在工作区根目录执行对应的 `west build` 命令。

共用代码按功能分为[存储和 USB](common/media/)、[PCM 输出格式](common/audio/) 和 [MP4 读取](common/video/)。

ESP-Hosted、USB HID、USB MSC 和 OV5640 的 DVP YUYV 输出使用
[示例补丁](patches/README.zh-CN.md)。可按需选择单个系列，或在 `west update` 后
执行以下命令应用全部示例补丁。脚本会在 Zephyr 仓库中暂存修改。

```sh
python zephyr-suniv-examples/patches/apply.py zephyr
python zephyr-suniv-examples/patches/apply.py zephyr status
```

## 应用示例

| 示例 | 功能 |
|---|---|
| [`applications/minimal`](applications/minimal/README.md) | 串口控制台、系统信息与复位 |
| [`applications/littlefs`](applications/littlefs/README.md) | 在 SPI NOR 上读写 LittleFS |
| [`applications/audio`](applications/audio/README.md) | 从 TF 卡或 U 盘播放 WAV、MP3、AAC、M4A、FLAC、Ogg Vorbis 和 Ogg Opus |
| [`applications/video`](applications/video/README.md) | MP4 播放、AAC 音画同步、暂停与定位 |
| [`applications/lvgl`](applications/lvgl/README.md) | LVGL v9 官方 demo、触摸与显示配置 |
| [`applications/reel_diagnostics`](applications/reel_diagnostics/README.md) | Reel 触控诊断界面和串口命令 |
| [`applications/esp-hosted`](applications/esp-hosted/README.md) | 通过 SPI1 连接 ESP32-C3/C5/C6 使用 Wi-Fi |

## 驱动示例

| 示例 | 功能 |
|---|---|
| [`drivers/audio`](drivers/audio/README.md) | 内置试音与麦克风回环 |
| [`drivers/display`](drivers/display/README.md) | 彩条、图层、缩放与写回 |
| [`drivers/video`](drivers/video/README.md) | VE 硬件解码 JPEG、MJPEG 和 H.264 |
| [`drivers/csi`](drivers/csi/README.md) | MangoPi R3 并行摄像头采集、直显和缩放预览 |
| [`drivers/cir`](drivers/cir/README.md) | 红外 NEC 遥控接收、扫描码与按键事件 |
| [`drivers/gpio`](drivers/gpio/README.md) | 引脚配置、电平和边沿中断 |
| [`drivers/i2c`](drivers/i2c/README.md) | TWI0 读写、异步传输与总线恢复 |
| [`drivers/lradc`](drivers/lradc/README.md) | 6 位 ADC 采样 |
| [`drivers/pwm`](drivers/pwm/README.md) | Reel 背光调节 |
| [`drivers/counter`](drivers/counter/README.md) | 定时器读数、周期与单次闹钟 |
| [`drivers/dma`](drivers/dma/README.md) | 内存复制与分散聚集传输 |
| [`drivers/watchdog`](drivers/watchdog/README.md) | 喂狗、停用与超时复位 |
| [`drivers/mmc`](drivers/mmc/README.md) | SD/MMC 卡读写和压力测试 |
| [`drivers/spi_nor`](drivers/spi_nor/README.md) | SPI NOR 识别、读取与 SPI DMA |
| [`drivers/usb_cdc_acm`](drivers/usb_cdc_acm/README.md) | USB 虚拟串口回环 |
| [`drivers/usb_hid`](drivers/usb_hid/README.md) | 自定义 64 字节 HID 报告 |
| [`drivers/usb_msc`](drivers/usb_msc/README.md) | 将 4 MiB RAM 盘共享给电脑 |
| [`drivers/usb_host_msc`](drivers/usb_host_msc/README.md) | 只读挂载 U 盘、列目录与文件校验 |
