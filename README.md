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
├── common/                     # shared watchdog keeper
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
│   ├── display/                # RGB display / DEBE / TCON
│   ├── usb_cdc_acm/            # USB OTG device CDC ACM loopback
│   ├── usb_msc/                # USB OTG device MSC over a RAM disk
│   ├── usb_hid/                # USB OTG device vendor-defined HID
│   └── usb_host_msc/           # USB host read-only MSC (U disk) + FAT
└── applications/
    ├── minimal/                # minimal console, shell, reboot
    ├── littlefs/               # LittleFS on SPI NOR
    ├── audio/                  # music playback + MIC->speaker loopback
    └── esp-hosted/             # ESP-Hosted-MCU Wi-Fi over SPI1
```

## Watchdog

Every example enables `CONFIG_WATCHDOG` and links `common/app_watchdog.c`
through `common/app_watchdog.cmake`. The keeper starts `wdt0` at 10 s from an
`APPLICATION` init hook and feeds it from the system workqueue only while the
application reports activity with `app_watchdog_ping()`:

- idle and shell-driven examples call `app_watchdog_run()` after init; the
  main thread pings once per second;
- LVGL applications ping from the LVGL timer.

A hung application stops pinging and the SoC resets within 10 s. The only
exception is `drivers/watchdog`, which drives the watchdog directly to test
the driver and deliberately does not link the keeper.

## Patches

The esp-hosted example requires the esp-hosted-mcu patch series applied to
the Zephyr checkout. After `west update`, from the workspace root:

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
| `drivers/display` | DEBE/TCON0 RGB, P0397BR009 (ST7701S), VSYNC double buffer, colour bars |
| `drivers/usb_cdc_acm` | USB device mode, MUSB UDC/PHY, CDC ACM echo, HS and FS |
| `drivers/usb_msc` | USB device MSC over a dedicated 4 MiB RAM disk, raw block fill/CRC/verify |
| `drivers/usb_hid` | USB device vendor-defined HID, 64-byte input/output/feature reports |
| `drivers/usb_host_msc` | USB host mode, read-only MSC (BOT/SCSI), FAT16/FAT32 list and file CRC |
| `applications/minimal` | UART console, tick, INTC, MMU/cache, shell, reboot |
| `applications/littlefs` | LittleFS mount, read/write, persistence |
| `applications/audio` | music playback DMA and MIC->speaker bidirectional DMA loopback |
| `applications/esp-hosted` | ESP-Hosted-MCU Wi-Fi over SPI1 on Evlers Reel / MangoPi R3 / Lichee Nano (ESP32-C3/C6/C5), board wiring, band/5 GHz (C5) |
