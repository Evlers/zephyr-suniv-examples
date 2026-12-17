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

The shared keeper arms `wdt0` for 10 s. The system workqueue checks once a
second for an application ping in the last 3 s. Idle examples ping from
`app_watchdog_run()` and LVGL applications ping from their UI timer. The
first successful feed after a real ping confirms the boot.

The examples under `drivers/` use priority 0 for the serial shell and 5 for
main. With `CONFIG_DRIVER_SHELL_WATCHDOG=y` the shell must also process
events. The probe works without keyboard input. Long commands must call
`shell_watchdog_progress()` after each completed chunk and yield CPU time to
main. The [watchdog example](drivers/watchdog/) controls the device directly
and uses the same shell check.

For recovery testing only, build with `-DCONFIG_DRIVER_SHELL_HANG_TEST=y`
after `--`. The `shell_hang` command blocks only the UART shell. The board
resets when the watchdog expires and loses any DDR-only image.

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
| `drivers/display` | DEBE/TCON0 RGB, P0397BR009 (ST7701S), VSYNC double buffer, colour bars |
| `drivers/usb_cdc_acm` | USB device mode, MUSB UDC/PHY, CDC ACM echo, HS and FS |
| `drivers/usb_msc` | USB device MSC over a dedicated 4 MiB RAM disk, raw block fill/CRC/verify |
| `drivers/usb_hid` | USB device vendor-defined HID, 64-byte input/output/feature reports |
| `drivers/usb_host_msc` | USB host mode, read-only MSC (BOT/SCSI), FAT16/FAT32 list and file CRC |
| `applications/minimal` | UART console, tick, INTC, MMU/cache, shell, reboot |
| `applications/littlefs` | LittleFS mount, read/write, persistence |
| `applications/audio` | music playback DMA and MIC->speaker bidirectional DMA loopback |
| `applications/esp-hosted` | ESP-Hosted-MCU Wi-Fi over SPI1 on Evlers Reel / MangoPi R3 / Lichee Nano (ESP32-C3/C6/C5), board wiring, band/5 GHz (C5) |
