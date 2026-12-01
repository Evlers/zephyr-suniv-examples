# zephyr-suniv-examples

[English](README.md) | [简体中文](README.zh-CN.md)

Driver and application examples for the Allwinner suniv family
(F1C100s / F1C200s).

This repository contains example sources, configuration, documentation and
measured test records only.

## Layout

```text
zephyr-suniv-examples/
└── samples/
    ├── drivers/
    │   ├── spi_nor/                # SPI NOR + flash/spi_id
    │   ├── dma/                    # NDMA/DDMA copies, block lists, SG
    │   ├── gpio/                   # PA-PF GPIO, PE0 interrupt self-test
    │   ├── mmc/                    # SD/MMC card read/write test
    │   └── counter/                # timer1/timer2 counter
    └── applications/
        ├── minimal/                # minimal console, shell, reboot
        └── littlefs/               # LittleFS on SPI NOR
```

## Examples

| Path | Contents |
| --- | --- |
| `samples/drivers/spi_nor` | SPI NOR, `jedec,spi-nor`, SFDP, `flash`/`spi_id` shell |
| `samples/drivers/dma` | NDMA/DDMA M2M, block lists, auto-split, `dma_copy`/`dma_sg` |
| `samples/drivers/gpio` | PA-PF GPIO, output/input/pull, PE0 edge IRQ |
| `samples/drivers/mmc` | SD/MMC init, multi-block/stress reads, write/restore |
| `samples/drivers/counter` | timer1 read-only counter, timer2 alarm/periodic |
| `samples/applications/minimal` | UART console, tick, INTC, MMU/cache, shell, reboot |
| `samples/applications/littlefs` | LittleFS mount, read/write, persistence |

## Record conventions

- Each example has its own `src/main.c`; there is no shared source directory;
- Test methods, commands, serial logs and results are in the example's
  `README.md`;
- Example devicetree overlays live in the example's `boards/` directory or at
  its root.
