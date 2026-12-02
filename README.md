# zephyr-suniv-examples

[简体中文](README.zh-CN.md) | English

Driver and application examples for the Allwinner suniv family
(F1C100s / F1C200s).

This repository contains example sources, configuration, documentation and
measured test records only.

## Layout

```text
zephyr-suniv-examples/
├── drivers/
│   ├── spi_nor/                # SPI NOR + flash/spi_id
│   ├── dma/                    # NDMA/DDMA copies, block lists, SG
│   ├── gpio/                   # PA-PF GPIO, PE0 interrupt self-test
│   ├── mmc/                    # SD/MMC card read/write test
│   ├── i2c/                    # TWI0 NS2009 IRQ/async test
│   ├── counter/                # timer1/timer2 counter
│   ├── usb_cdc_acm/            # USB OTG device CDC ACM loopback
│   ├── usb_msc/                # USB OTG device MSC over a RAM disk
│   ├── usb_hid/                # USB OTG device vendor-defined HID
│   └── usb_host_msc/           # USB host read-only MSC (U disk) + FAT
└── applications/
    ├── minimal/                # minimal console, shell, reboot
    └── littlefs/               # LittleFS on SPI NOR
```

## Examples

| Path | Contents |
| --- | --- |
| `drivers/spi_nor` | SPI NOR, `jedec,spi-nor`, SFDP, `flash`/`spi_id` shell |
| `drivers/dma` | NDMA/DDMA M2M, block lists, auto-split, `dma_copy`/`dma_sg` |
| `drivers/gpio` | PA-PF GPIO, output/input/pull, PE0 edge IRQ |
| `drivers/mmc` | SD/MMC init, multi-block/stress reads, write/restore |
| `drivers/i2c` | TWI0 IRQ + async callback, NS2009 reads, repeated START, NACK and recovery |
| `drivers/counter` | timer1 read-only counter, timer2 alarm/periodic |
| `drivers/usb_cdc_acm` | USB device mode, MUSB UDC/PHY, CDC ACM echo, HS and FS; verified on hardware |
| `drivers/usb_msc` | USB device MSC over a dedicated 4 MiB RAM disk, raw block fill/CRC/verify |
| `drivers/usb_hid` | USB device vendor-defined HID, 64-byte input/output/feature reports |
| `drivers/usb_host_msc` | USB host mode, read-only MSC (BOT/SCSI), FAT16/FAT32 list and file CRC |
| `applications/minimal` | UART console, tick, INTC, MMU/cache, shell, reboot |
| `applications/littlefs` | LittleFS mount, read/write, persistence |

## Record conventions

- Each example has its own `src/main.c`; there is no shared source directory;
- Test methods, commands, serial logs and results are in the example's
  `README.md`;
- Example devicetree overlays live in the example's `boards/` directory or at
  its root.
