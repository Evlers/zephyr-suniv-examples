# zephyr-suniv-examples

[简体中文](README.zh-CN.md) | English

Zephyr applications and driver examples for Allwinner suniv (F1C100s / F1C200s).
See the [workspace guide](https://github.com/Evlers/suniv-zephyr-meta) for setup and flashing.
Choose an example below and run its `west build` command from the workspace root.

Shared code covers [storage and USB](common/media/), [PCM output formats](common/audio/) and [MP4 input](common/video/).

ESP-Hosted, USB HID, USB MSC and OV5640 DVP YUYV output use
[example patches](patches/README.md). Select a single series or run the
following commands after `west update` to apply all example patches.
The script stages changes in the Zephyr checkout.

```sh
python zephyr-suniv-examples/patches/apply.py zephyr
python zephyr-suniv-examples/patches/apply.py zephyr status
```

## Applications

| Example | Features |
|---|---|
| [`applications/minimal`](applications/minimal/README.md) | UART console, system information and reset |
| [`applications/littlefs`](applications/littlefs/README.md) | LittleFS on SPI NOR |
| [`applications/audio`](applications/audio/README.md) | WAV, MP3, AAC, M4A, FLAC, Ogg Vorbis and Ogg Opus playback from TF or USB storage |
| [`applications/video`](applications/video/README.md) | MP4 playback, AAC sync, pause and seek |
| [`applications/lvgl`](applications/lvgl/README.md) | LVGL v9 demos, touch and display options |
| [`applications/reel_diagnostics`](applications/reel_diagnostics/README.md) | Reel diagnostics via touch UI or shell |
| [`applications/esp-hosted`](applications/esp-hosted/README.md) | Wi-Fi over SPI1 with ESP32-C3/C5/C6 |

## Drivers

| Example | Features |
|---|---|
| [`drivers/audio`](drivers/audio/README.md) | Audio playback and microphone loopback |
| [`drivers/display`](drivers/display/README.md) | Colour bars, overlays, scaling and write-back |
| [`drivers/video`](drivers/video/README.md) | VE hardware decoding of JPEG, MJPEG and H.264 |
| [`drivers/csi`](drivers/csi/README.md) | MangoPi R3 DVP camera capture, direct display and scaled preview |
| [`drivers/cir`](drivers/cir/README.md) | Infrared NEC receiver with scancodes and key events |
| [`drivers/gpio`](drivers/gpio/README.md) | Pin configuration, levels and edge interrupts |
| [`drivers/i2c`](drivers/i2c/README.md) | TWI0 transfers, asynchronous I/O and bus recovery |
| [`drivers/lradc`](drivers/lradc/README.md) | 6-bit ADC sampling |
| [`drivers/pwm`](drivers/pwm/README.md) | Reel backlight control |
| [`drivers/counter`](drivers/counter/README.md) | Timer reads, periodic timers and one-shot alarms |
| [`drivers/dma`](drivers/dma/README.md) | Memory copies and scatter-gather transfers |
| [`drivers/watchdog`](drivers/watchdog/README.md) | Watchdog feeding, disable and timeout reset |
| [`drivers/mmc`](drivers/mmc/README.md) | SD/MMC reads, writes and stress tests |
| [`drivers/spi_nor`](drivers/spi_nor/README.md) | SPI NOR identification, reads and SPI DMA |
| [`drivers/usb_cdc_acm`](drivers/usb_cdc_acm/README.md) | USB virtual serial port loopback |
| [`drivers/usb_hid`](drivers/usb_hid/README.md) | Custom 64-byte HID reports |
| [`drivers/usb_msc`](drivers/usb_msc/README.md) | Expose a 4 MiB RAM disk over USB |
| [`drivers/usb_host_msc`](drivers/usb_host_msc/README.md) | Read-only USB drive access and file CRC |
