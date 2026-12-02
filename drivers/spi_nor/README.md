# spi_nor

SPI0 NOR 测试 app（M4）：`spi_suniv` 驱动（Zephyr `spi_context` 框架）+
Zephyr `jedec,spi-nor` + 运行时 SFDP，提供 `flash`/`spi_id` shell 命令。
SPI 框架回归记录见下方[串口记录](#串口记录)。

## 硬件

- SPI0：PC0=CLK、PC1=CS0、PC2=MISO、PC3=MOSI，全部 function 2，50 MHz；
- Flash：Winbond W25Q128，JEDEC `EF 40 18`，16 MiB，SFDP，64 KiB 擦除块；
- 片选使用控制器手动 CS（`TCR.SS_OWNER=1`，`SS_LEVEL=0` 选中）。

容易踩的坑：

- suniv PIO 复用寄存器是**每引脚 4 bit**（低 3 位功能号），不是老 sunxi 的 3 bit；
- SPI FIFO 必须按**字节**访问（32 位访问一次进出 4 字节）；
- 板级资料里的 MOSI/MISO 标签可能相反；以芯片引脚表为准：PC2=MISO、PC3=MOSI。

## 测试方法

```text
device list
spi_id
flash page_info flash0 0
flash read flash0 0 16
flash write flash0 0 0xdeadbeef
flash read flash0 0 16
flash erase flash0 0
flash read flash0 0 16
spi_tx_test 578
spi_tx_test 8192
spi_duplex_test 1024
spi_duplex_test 2047
spi_duplex_test 8192
```

- `spi_id` 绕过 flash 驱动，用原始 SPI 读 RDID（0x9F）并打印 PIO/SPI 寄存器；
- `flash write` 会打印 `Write OK.` / `Verified.`；
- `spi_tx_test <dummy>` 发 TX-only 的 0x03 read 命令，测试 TX DMA 的
  阈值、单块/多块 block list 和 <32 B 尾部；
- `spi_duplex_test <len>` 发等长 TX/RX 的全双工 0x03 read，打印
  RX 数据 CRC，用于验证 RX+TX 同时 DMA 和 32 B 尾部回退；
- 测试完把第 0 页擦回空白，避免影响“复位进 FEL”。

## 实测结果（2026-11-27）

```text
spi_id        → rx=ff ef 40 18（JEDEC EF 40 18，W25Q128）
device list   → spi@1c05000 (READY), flash@0 (READY)
flash page_info flash0 0 → 64 KiB 页
flash write flash0 0 0xdeadbeef → Write OK / Verified
flash read  flash0 0 16 → ef be ad de
flash erase flash0 0 → Erase success
flash read  flash0 0 16 → ff ff ...
```

128 字节的分块读也验证过（LittleFS 测试时看到 superblock），说明 >64 字节的
FIFO 分块路径正常。

## spi_context + DT 驱动接入回归（2026-11-27）

`spi_suniv` 已从自定义 buffer 循环迁移到 Zephyr 标准 `spi_context`
（buffer/CS/locking/completion），并改用 DT 的 `pinctrl-0`、`clocks`、
`resets` 引用 suniv pinctrl/clock/reset 驱动；驱动内不再直接写 PIO/CCU。
完整串口记录见下方[串口记录](#串口记录)：

```text
device list → clock-controller / reset-controller / serial / spi / flash 全部 READY
spi_id      → ret=0 rx=ff ef 40 18
flash read flash0 0 16 → ff ff ...（0x0 启动区保持空白）
```

## SPI RX/TX DMA（2026-11-30 通用 block list 重构）

`prj.conf` 的 `CONFIG_DMA=y` + `CONFIG_SPI_SUNIV_DMA=y` 打开 DMA。
`spi_suniv` 不再每次只提交一个 512 B block，而是把一批传输组织成 DMA
**block list** 交给通用 `dma_suniv` 驱动：

- 默认 `CONFIG_SPI_SUNIV_DMA_BLOCKS=4`、`CONFIG_SPI_SUNIV_DMA_CHUNK=4096`，
  一批最多 4 × 4 KiB；RX/TX 各有 4 个 32 B 对齐的 bounce slot；
- 每批长度先向下取整到 RX trigger 的整数倍（32 B），块大小全部是 32 B
  的倍数；整条传输最后不足 32 B 的尾巴由 CPU PIO 处理，**不会生成小于
  32 B 的 DMA block**；
- `dma_suniv` 没有 LLI，收到 block list 后在完成中断里逐块重新装载
  SRC/DST/COUNT/CFG；一个 `dma_config` + `dma_start` 可以覆盖整批；
- RX-only、TX-only、等长全双工三条路径都使用这个 block list。TX-only
  仍用 32-bit/4-beat DMA，但批长度也按 32 B 对齐，因此 TX 的 CPU 尾部
  同样是 <32 B，不会提交小于 32 B 的 DMA block。

SPI0 节点声明：

```text
dmas = <&dma 0>, <&dma 1>;
dma-names = "rx", "tx";
dma-slot = <4>;
```

DMA 控制器是 ``dma_suniv` 驱动`：RX 用 NDMA 通道 0，
TX 用 NDMA 通道 1，SPI0 RX/TX DRQ 都是 0x04。

关键寄存器语义：

- RX：`FCR.RF_DRQ_EN` 打开 RX FIFO DMA 请求，`FCR.RX_TRIG=32`；
  `MBC=` 本批长度，`MTC=BCC.STC=` 本批真实 TX 字节数（后续批为 0），
  控制器为剩余 burst 产生 dummy clocks；`TCR.DDB=0`（dummy burst 为 0），
  `TCR.DDB` 只决定 dummy 位电平，不负责产生 dummy clocks；
- TX-only：`TCR.DHB=1` 丢弃 RX 流，`FCR.TF_DRQ_EN` + `FCR.TX_TRIG=32`
  打开 TX FIFO DMA 请求；
- 全双工：RX/TX 两路都用 8-bit/1-beat DMA（无对齐 padding），两个
  block list 的块大小完全一致，`FCR.RF_DRQ_EN|TF_DRQ_EN`、两个 trigger
  都是 32，MTC/BCC 等于本批长度；
- `GCR.TP_EN` 只在本次传输有 RX 时置 1（RX FIFO 满时暂停发送），TX-only
  时清 0；之前是初始化后常开；
- RX/TX 各有一组 32 B 对齐的 bounce slot，DMA 前后维护 cache；RX 数据按
  `spi_context` 段消费，跳过 SPI NOR 的 NULL 命令前缀。

打开 `CONFIG_SPI_SUNIV_DMA_TRACE=y` 可打印路径确认（最终 app 配置关闭，
Kconfig 默认 `n`）：

```text
spi_suniv: dma_ready rx=1 tx=1 rxch=0 txch=1 slot=4
spi_suniv: xfer tx=5 rx=85 ready=1/1 eligible=1/0/0
spi_suniv: RX DMA active (1 block(s))
spi_suniv: TX DMA active (1 block(s))
spi_suniv: full-duplex DMA active (1 block(s))
```

### 实测结果

旧记录仍保留在下方[串口记录](#串口记录)（RX、TX、RX+TX）。

2026-11-30 block list 重构后复测：

- `flash read flash0 0x100000 16384` 串口 dump 与
  `xfel spinor read 0x100000 16384` 二进制逐字节相同，CRC32
  `0x2ef5c087`；其中 8 KiB 的 CRC32 为 `0x65079f0f`。该读走 RX-only
  block list DMA。
- 全双工 `spi_duplex_test` 的 `65/1024/1025/1028` 和
  `2047/2048/2049/4096/8192` 都 `ret=0`，RX CRC 与同一份 16 KiB
  xfel 数据按 `rx[4..]` 计算的结果一致；`8192` 的 CRC32 为
  `0xb947cac9`。2047 B 的 DMA 块为 2016 B，最后 31 B 走 PIO；8192 B
  全双工拆成两个 4 KiB block，仍只提交一次 block list。
- TX-only `spi_tx_test` 的 `578/1024/2047/2048/2052/4096/8192` 都
  `ret=0`，覆盖单块/多块 block list 和 <32 B 尾部。
- `flash erase flash0 0x200000` 后写 16 个 dword（64 B 页写），
  `flash write` 报 `Write OK / Verified.`，回读 64 B 与写入值一致；
  该操作的 68 B TX（4 B 命令 + 64 B 数据）走 TX DMA 64 B + PIO 4 B。
- `spi_id` 仍为 `ff ef 40 18`；寄存器检查 `gcr=0x00000083`
  （RX 传输时 TP_EN=1）、`tcr=0x000000c4`（DDB=0）。
- 2026-11-28 LittleFS 回归仍有效：读走 RX DMA，LittleFS 16 B prog 写
  走 TX-only PIO。详见 [littlefs/README.md](../../applications/littlefs/README.md)。

## 串口记录

<details>
<summary>serial-spi-context.txt</summary>

```text
*** Booting Zephyr OS build v4.5.0 ***
Hello F1C200s / MangoPi R3 from Zephyr (mangopi_r3/f1c200s)

device list
devices:
- clock-controller (READY)
  DT node labels: cctl
- reset-controller (READY)
  DT node labels: rctl
- serial@1c25400 (READY)
  DT node labels: uart1
- spi@1c05000 (READY)
  DT node labels: spi0
- flash@0 (READY)
  DT node labels: flash0
spi_id
spi 50000000 Hz ret=0 rx=ff ef 40 18
pio cfg=00002222 dat=00000000 drv=000000aa pul=00000014
spi gcr=00000083 tcr=000000c4 isr=00000032 fsr=00000000
spi ccr=00001001 mbc=00000000 mtc=00000000 bcc=00000000
flash read 0 16
00000000: ff ff ff ff ff ff ff ff  ff ff ff ff ff ff ff ff |........ ........|
```

</details>

<details>
<summary>serial-dma.txt</summary>

```text
=== SPI RX DMA activation (CONFIG_SPI_SUNIV_DMA_TRACE=y) ===
spi_suniv: dma_ready rx=1 tx=1 rxch=0 txch=1 slot=4
spi_suniv: xfer tx=5 rx=85 ready=1 eligible=1 tx_eligible=0
spi_suniv: RX DMA active
*** Booting Zephyr OS build v4.5.0 ***
Hello F1C200s / MangoPi R3 from Zephyr (mangopi_r3/f1c200s)

flash read flash0 0x100000 256
00100000: 01 00 00 00 f0 0f ff f7  6c 69 74 74 6c 65 66 73 |........ littlefs|
00100010: 2f e0 00 10 01 00 02 00  00 00 01 00 f0 00 00 00 |/....... ........|
00100020: ff 00 00 00 ff ff ff 7f  fe 03 00 00 7f ef fc 10 |........ ........|
00100030: 10 00 00 00 e5 39 4c c0  0f f0 00 0c 69 2f cb 6e |.....9L. ....i/.n|
00100040: ff ff ff ff ff ff ff ff  ff ff ff ff ff ff ff ff |........ ........|
00100050: ff ff ff ff ff ff ff ff  ff ff ff ff ff ff ff ff |........ ........|

=== final build (CONFIG_SPI_SUNIV_DMA_TRACE=n) ===
spi_id
spi 50000000 Hz ret=0 rx=ff ef 40 18
pio cfg=00002222 dat=00000000 drv=000000aa pul=00000014
spi gcr=00000083 tcr=000002c4 isr=00000032 fsr=00000000
spi ccr=00001001 mbc=00000000 mtc=00000000 bcc=00000000

flash read 0x100000 1024
00100000: 01 00 00 00 f0 0f ff f7  6c 69 74 74 6c 65 66 73 |........ littlefs|
00100010: 2f e0 00 10 01 00 02 00  00 00 01 00 f0 00 00 00 |/....... ........|
00100020: ff 00 00 00 ff ff ff 7f  fe 03 00 00 7f ef fc 10 |........ ........|
00100030: 10 00 00 00 e5 39 4c c0  0f f0 00 0c 69 2f cb 6e |.....9L. ....i/.n|

=== host-side CRC verification against xfel ===
# trace build: eight separate flash read 0x100000 + n*0x400 1024 commands
# (each 1 KiB SPI transfer = two 512 B DMA chunks; later chunk has MTC=0)
xfel spinor read 0x100000 8192 /tmp/ref_100000.bin
xfel reference:      8192 bytes, crc32 0x65079f0f
Zephyr DMA read:     8192 bytes, crc32 0x65079f0f
match: True

# final build, trace off: single 1 KiB flash read
xfel reference:      1024 bytes, crc32 0xddf3bb22
Zephyr DMA read:     1024 bytes, crc32 0xddf3bb22
match: True
```

</details>

<details>
<summary>serial-tx-dma.txt</summary>

```text
=== trace build: SPI TX DMA path ===
spi_suniv: dma_ready rx=1 tx=1 rxch=0 txch=1 slot=4
*** Booting Zephyr OS build v4.5.0 ***
Hello F1C200s / MangoPi R3 from Zephyr (mangopi_r3/f1c200s)

flash erase flash0 0
Erase success.
flash write flash0 0 0x11223344 0x11223344 0x11223344 0x11223344 0x11223344 0x11223344 0x11223344 0x11223344 0x11223344 0x11223344 0x11223344 0x11223344 0x11223344 0x11223344 0x11223344 0x11223344
spi_suniv: TX DMA active
Write OK.
Verified.
flash read flash0 0 64
00000000: 44 33 22 11 44 33 22 11  44 33 22 11 44 33 22 11 |D3".D3". D3".D3".|
00000010: 44 33 22 11 44 33 22 11  44 33 22 11 44 33 22 11 |D3".D3". D3".D3".|
00000020: 44 33 22 11 44 33 22 11  44 33 22 11 44 33 22 11 |D3".D3". D3".D3".|
00000030: 44 33 22 11 44 33 22 11  44 33 22 11 44 33 22 11 |D3".D3". D3".D3".|
flash erase flash0 0
Erase success.
flash read flash0 0 16
00000000: ff ff ff ff ff ff ff ff  ff ff ff ff ff ff ff ff |........ ........|

=== final build: TX-only PIO and DMA lengths ===
flash erase flash0 0
Erase success.
flash write flash0 0 0xdeadbeef
Write OK.
Verified.
flash read flash0 0 16
00000000: ef be ad de ff ff ff ff  ff ff ff ff ff ff ff ff |........ ........|
flash erase flash0 0
Erase success.
flash write flash0 0 <16 x 0x11223344>
Write OK.
Verified.
flash read flash0 0 64
00000000: 44 33 22 11 44 33 22 11  44 33 22 11 44 33 22 11 |D3".D3". D3".D3".|
00000010: 44 33 22 11 44 33 22 11  44 33 22 11 44 33 22 11 |D3".D3". D3".D3".|
00000020: 44 33 22 11 44 33 22 11  44 33 22 11 44 33 22 11 |D3".D3". D3".D3".|
00000030: 44 33 22 11 44 33 22 11  44 33 22 11 44 33 22 11 |D3".D3". D3".D3".|
flash erase flash0 0
Erase success.
flash read flash0 0 16
00000000: ff ff ff ff ff ff ff ff  ff ff ff ff ff ff ff ff |........ ........|
spi_tx_test 578
SPI TX test: dummy=578 total=582 ret=0
spi_tx_test 1024
SPI TX test: dummy=1024 total=1028 ret=0
```

</details>

<details>
<summary>serial-duplex-dma.txt</summary>

```text
=== trace build: full-duplex SPI DMA ===
spi_suniv: dma_ready rx=1 tx=1 rxch=0 txch=1 slot=4
spi_suniv: xfer tx=5 rx=85 ready=1/1 eligible=1/0/0
spi_suniv: RX DMA active
*** Booting Zephyr OS build v4.5.0 ***
Hello F1C200s / MangoPi R3 from Zephyr (mangopi_r3/f1c200s)

spi_duplex_test 64
SPI duplex test: len=64 ret=0 rx[4..11]=01 00 00 00 f0 0f ff f7 crc=9134d096

spi_duplex_test 65
spi_suniv: full-duplex DMA active
SPI duplex test: len=65 ret=0 rx[4..11]=01 00 00 00 f0 0f ff f7 crc=ff9134d0

spi_duplex_test 1024
SPI duplex test: len=1024 ret=0 rx[4..11]=01 00 00 00 f0 0f ff f7 crc=1aee44a6

spi_duplex_test 1028
SPI duplex test: len=1028 ret=0 rx[4..11]=01 00 00 00 f0 0f ff f7 crc=ddf3bb22

spi_duplex_test 1025
SPI duplex test: len=1025 ret=0 rx[4..11]=01 00 00 00 f0 0f ff f7 crc=c0afe899
```

</details>
