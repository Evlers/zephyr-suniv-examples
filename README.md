# zephyr-suniv-examples

[简体中文](README.zh-CN.md) | English

Driver and application examples for the Allwinner suniv family
(F1C100s / F1C200s).

This repository contains example sources, shared helpers, configuration,
Zephyr patch series and documentation.

This repository is the `zephyr-suniv-examples` west project of the
[suniv Zephyr workspace](https://github.com/Evlers/suniv-zephyr-meta). The
workspace repository carries the west manifest, the environment setup and the
complete build and flashing workflow. Build the examples from the workspace
root; build directories live under `build/<name>` at the workspace root, not
inside this repository.

## Layout

```text
zephyr-suniv-examples/
├── common/                     # shared display write-back guard and video helpers
│   ├── media/                  # persistent FAT mounts, hot-plug remount and USB MSC sharing
│   └── video/                  # MP4 reader and time mapping, AVC sample normalization, file source and USB helpers
├── patches/                    # Zephyr patch series used by the examples
├── drivers/
│   ├── spi_nor/                # SPI NOR + flash/spi_id
│   ├── dma/                    # NDMA/DDMA copies, block lists, SG
│   ├── gpio/                   # PA-PF GPIO, PE0 interrupt self-test
│   ├── mmc/                    # SD/MMC card read/write test
│   ├── i2c/                    # TWI0 NS2009 IRQ/async test
│   ├── counter/                # timer1/timer2 counter
│   ├── lradc/                  # 6-bit LRADC sampling
│   ├── pwm/                    # Evlers Reel backlight PWM
│   ├── watchdog/               # manual SoC watchdog test
│   ├── display/                # RGB display / DEBE / TCON
│   ├── audio/                  # internal codec melody + MIC loopback test
│   ├── video/                  # VE driver tests for JPEG, MJPEG and MP4/AVC
│   ├── usb_cdc_acm/            # USB OTG device CDC ACM loopback
│   ├── usb_msc/                # USB OTG device MSC over a RAM disk
│   ├── usb_hid/                # USB OTG device vendor-defined HID
│   └── usb_host_msc/           # USB host read-only MSC (U disk) + FAT
└── applications/
    ├── minimal/                # minimal console, shell, reboot
    ├── littlefs/               # LittleFS on SPI NOR
    ├── audio/                  # WAV playback over /SD:, /USB: or /DDR:
    ├── video_player/           # MP4 AVC/AAC playback with audio-master sync, pause, resume and seek
    └── esp-hosted/             # ESP-Hosted-MCU Wi-Fi over SPI1
```

## Patches

The esp-hosted example requires the esp-hosted-mcu patch series applied to
the Zephyr checkout. The USB HID example uses the `usbd_hid` patch to stop
requeuing cancelled OUT transfers when the interface is disabled; the USB MSC
example uses the `usbd_msc` patch for fixed-width INQUIRY fields. After
`west update`, from the workspace root:

```sh
python zephyr-suniv-examples/patches/apply.py zephyr
python zephyr-suniv-examples/patches/apply.py zephyr status
```

See [patches/README.md](patches/README.md) for the series and their upstream
status.

## Examples

| Path | Contents |
| --- | --- |
| `drivers/spi_nor` | SPI NOR, `jedec,spi-nor`, SFDP, `flash`/`spi_id` shell |
| `drivers/dma` | NDMA/DDMA M2M, block lists, auto-split, `dma_copy`/`dma_sg` |
| `drivers/gpio` | PA-PF GPIO, output/input/pull, PE0 edge IRQ |
| `drivers/mmc` | SD/MMC init, multi-block/stress reads, write/restore |
| `drivers/i2c` | TWI0 IRQ + async callback, NS2009 reads, repeated START, NACK and recovery |
| `drivers/counter` | timer1 read-only counter, timer2 alarm/periodic |
| `drivers/lradc` | Single-channel 6-bit LRADC sampling and ADC shell |
| `drivers/pwm` | suniv two-channel PWM, Evlers Reel PE6 backlight, safe off |
| `drivers/watchdog` | Start, feed, disable and verify timeout reset with `wdt_test` |
| `drivers/display` | DEBE/TCON0 RGB, P0397BR009 (ST7701S), VSYNC double buffer, colour bars |
| `drivers/audio` | internal audio codec melody playback DMA and MIC->speaker bidirectional DMA loopback test |
| `drivers/video` | VE JPEG/MJPEG and MP4/AVC driver tests with DEFE display on Evlers Reel / MangoPi R3 / Lichee Nano, optional FAT/SD/USB playback and USB MSC transfer |
| `drivers/usb_cdc_acm` | USB device mode, MUSB UDC/PHY, CDC ACM echo, HS and FS |
| `drivers/usb_msc` | USB device MSC over a dedicated 4 MiB RAM disk, raw block fill/CRC/verify |
| `drivers/usb_hid` | USB device vendor-defined HID, 64-byte input/output/feature reports |
| `drivers/usb_host_msc` | USB host mode, read-only MSC (BOT/SCSI), FAT16/FAT32 list and file CRC |
| `applications/minimal` | UART console, tick, INTC, MMU/cache, shell, reboot |
| `applications/littlefs` | LittleFS mount, read/write, persistence |
| `applications/audio` | WAV PCM16 playback over `/SD:`, `/USB:` or `/DDR:`, `fs` shell, USB MSC transfer to TF/DDR |
| [`applications/video_player`](applications/video_player/README.md) | MP4 AVC/AAC playback with Zephyr Video M2M and audio-master sync, pause, resume, seek, USB MSC transfer |
| `applications/esp-hosted` | ESP-Hosted-MCU Wi-Fi over SPI1 on Evlers Reel / MangoPi R3 / Lichee Nano (ESP32-C3/C6/C5), board wiring, band/5 GHz (C5) |
