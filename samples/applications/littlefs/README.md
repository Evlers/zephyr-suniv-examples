# littlefs

LittleFS 文件系统测试 app（M5）：SPI NOR + `FILE_SYSTEM` +
`FILE_SYSTEM_LITTLEFS` + `fs` shell。串口实测记录见
下方[串口记录](#串口记录)。

## 分区

SPI NOR 的 `partitions`：

| 区域 | 用途 |
| --- | --- |
| `0x000000`–`0x00ffff` | bootloader |
| `0x100000`–`0x8fffff` | application image |
| `0x900000`–`0xffffff` | `storage_partition`（7 MiB），LittleFS |

`storage_partition` 位于 application 之后。这个示例只使用 storage；如果应用
镜像由 bootloader 从 `0x100000` 加载，不能与 `0x900000` 之后的文件系统重叠。

## 测试方法

空分区第一次挂载会自动格式化：

```text
fs mount littlefs /lfs
fs statvfs /lfs
fs ls /lfs
fs write /lfs/hello 68 65 6c 6c 6f 2d 66 31 63 32 30 30 73
fs ls /lfs
fs cat /lfs/hello
fs read /lfs/hello 32
```

### shell 行为注意

- `fs write` 的数据参数按**十六进制字节**解析；`hello-f1c200s` 要写成
  `68 65 6c 6c 6f 2d 66 31 63 32 30 30 73`。
- `fs mount littlefs /lfs` 对空白或损坏的卷会**自动格式化**；Zephyr 4.5 的
  `fs` shell 没有 `mkfs` / `unmount` 命令。要验证“损坏时不格式化”，只能在
  C 代码里用 `FS_MOUNT_FLAG_NO_FORMAT` 调用 `fs_mount()`。
- 单条 `fs write` 受 `CONFIG_SHELL_CMD_BUFF_SIZE=256` 限制，实际一次约
  70–80 字节；更大的文件用 `fs write <path> -o <offset> <data...>` 分段写
  （shell 内部每次按 64 字节刷盘）。
- `fs read <path> [<count> [<offset>]]` 按长度读取；`fs cat` 直接输出。

### 持久化测试

1. `kernel reboot cold`；Flash 中有有效 bootloader/镜像时会重新启动应用；
2. 需要回 FEL 时用应用 shell 的 `fel`；
3. 重新挂载并读取文件。FEL-only 流程则在回 FEL 后重新刷入。

## 实测结果（2026-11-27）

完整串口记录：下方[串口记录](#串口记录)（UART1，115200 8N1，
已过滤 `tick` 和 prompt 行）。第一轮写入 `test` 后 `kernel reboot cold` →
FEL → 重新刷入，再挂载读取：

```text
fs mount littlefs /lfs → Successfully mounted littlefs at /lfs
fs statvfs /lfs        → bsize 16, frsize 65536, blocks 240, bfree 238
fs ls /lfs             → hello (13 B), test (4 B)
fs cat /lfs/hello      → hello-f1c200s
fs write /lfs/test 74 65 73 74
fs read /lfs/test 16   → File size: 4，74 65 73 74 "test"
```

重新刷入后 `hello`（13 字节）和 `test`（4 字节）都还在，文件系统持久化正常；
`statvfs` 两次都显示 240 个 64 KiB 块。

### spi_context + DT 驱动接入回归（2026-11-27）

`spi_suniv` 迁移到 `spi_context`，并改用 DT 的 `pinctrl-0`/`clocks`/`resets`
（suniv pinctrl/clock/reset 驱动）后重新验证 LittleFS：写入 `review_fix`
（10 字节），`kernel reboot cold` → FEL → 重新刷入，再挂载读取仍为
`review_fix`。`device list` 同时显示 clock-controller、reset-controller、
uart1、spi0、flash0 全部 READY。完整记录见
下方[串口记录](#串口记录)：

```text
fs write /lfs/review_fix 72 65 76 69 65 77 5f 66 69 78
fs ls /lfs             → dt_driver (9 B), hello (13 B), review_fix (10 B),
                         spi_ctx (11 B), test (4 B)
fs cat /lfs/review_fix → review_fix
fs statvfs /lfs        → bsize 16, frsize 65536, blocks 240, bfree 238
```

### SPI RX/TX DMA 回归（2026-11-28）

`samples/applications/littlefs/prj.conf` 打开 `CONFIG_DMA=y` + `CONFIG_SPI_SUNIV_DMA=y`
后，LittleFS 的 SPI NOR 读取（RX ≥ 64 B）走 RX DMA；写入的 LittleFS
prog 单元是 16 B，低于 SPI DMA 的 64 B 阈值，因此走 TX-only PIO。
完整记录见下方[串口记录](#串口记录)：

```text
fs mount littlefs /lfs → Successfully mounted littlefs at /lfs
fs ls /lfs             → dma_test (8 B), dt_driver, hello, review_fix,
                         spi_ctx, test, tx_test (7 B)
fs cat /lfs/tx_test    → tx_test
fs statvfs /lfs        → bsize 16, frsize 65536, blocks 240, bfree 238
```

写入 `dma_test`（`64 6d 61 5f 74 65 73 74`）和 `tx_test`
（`74 78 5f 74 65 73 74`）后 `kernel reboot cold` → FEL → 重新刷入，再挂载
读取仍存在；最终镜像下文件系统读写路径都正常。

### block list DMA 回归（2026-11-30）

SPI DMA 改成通用 block list 后再次验证：`fs mount littlefs /lfs` 成功，
`fs ls`/`fs cat review_fix`/`fs cat hello` 内容不变；写入
`dma_blk`（`64 6d 61 5f 62 6c 6f 63 6b`）后 `kernel reboot cold` → FEL →
重新刷入，`fs cat /lfs/dma_blk` 仍为 `dma_block`。读路径走 RX block list
DMA，16 B LittleFS prog 写仍走 TX-only PIO。

### 可选性能调整

默认 LittleFS 参数是 read/prog 16 B、cache 64 B、lookahead 32 B，
`statvfs` 显示 `bsize 16`。顺序读写吞吐主要受小 read/prog 单元限制；确认
功能稳定后可把 read/prog/cache 提到 NOR 页大小 256 B：

```conf
CONFIG_FS_LITTLEFS_READ_SIZE=256
CONFIG_FS_LITTLEFS_PROG_SIZE=256
CONFIG_FS_LITTLEFS_CACHE_SIZE=256
```

会多占 RAM；`LOOKAHEAD_SIZE` 默认 32 已能覆盖 240 个块（每字节跟踪 8 块），
不必改。已有卷可以直接继续挂载，性能对比前建议先清空测试文件。

## 串口记录

以下记录采集于 FEL-only 流程；如果 Flash `0x0` 已有 bootloader，回 FEL 使用
应用 shell 的 `fel`。

<details>
<summary>serial-test.txt</summary>

```text
F1C200s LittleFS test transcript
Date: 2026-11-27 18:22:25
Image: apps/f1c200s_fs (build/f1c200s_fs/zephyr/zephyr.bin)
Serial: UART1 PA2/PA3 115200 8N1; 'tick'/prompt lines filtered

=== Session 1: mount existing FS, write and read ===
fs mount littlefs /lfs
Successfully mounted littlefs at /lfs

fs statvfs /lfs
bsize 16, frsize 65536, blocks 240, bfree 238

fs ls /lfs
      13 hello

fs cat /lfs/hello
hello-f1c200s

fs write /lfs/test 74 65 73 74

fs ls /lfs
      13 hello
       4 test

fs cat /lfs/test
test

fs read /lfs/test 16
File size: 4
00000000  74 65 73 74                                      test

=== Session 2: kernel reboot cold -> FEL -> reflash -> mount again ===
fs mount littlefs /lfs
Successfully mounted littlefs at /lfs

fs ls /lfs
      13 hello
       4 test

fs cat /lfs/test
test

fs cat /lfs/hello
hello-f1c200s

fs statvfs /lfs
bsize 16, frsize 65536, blocks 240, bfree 238
```

</details>

<details>
<summary>serial-spi-context.txt</summary>

```text
=== session 1: final DT drivers ===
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
fs mount littlefs /lfs
Successfully mounted littlefs at /lfs
fs ls /lfs
       9 dt_driver
      13 hello
      11 spi_ctx
       4 test
fs cat /lfs/dt_driver
dt_driver
fs write /lfs/review_fix 72 65 76 69 65 77 5f 66 69 78
fs ls /lfs
       9 dt_driver
      13 hello
      10 review_fix
      11 spi_ctx
       4 test
fs cat /lfs/review_fix
review_fix
fs statvfs /lfs
bsize 16, frsize 65536, blocks 240, bfree 238

=== session 2: after reboot to FEL and reflash ===
fs mount littlefs /lfs
Successfully mounted littlefs at /lfs
fs ls /lfs
       9 dt_driver
      13 hello
      10 review_fix
      11 spi_ctx
       4 test
fs cat /lfs/review_fix
review_fix
fs statvfs /lfs
bsize 16, frsize 65536, blocks 240, bfree 238
```

</details>

<details>
<summary>serial-dma.txt</summary>

```text
=== session 1: SPI RX DMA, write dma_test (CONFIG_SPI_SUNIV_DMA_TRACE=y) ===
spi_suniv: dma_ready=1 dev=0x800194e8 ch=0 slot=4
spi_suniv: xfer tx=5 rx=85 ready=1 eligible=1
spi_suniv: RX DMA active
*** Booting Zephyr OS build v4.5.0 ***
Hello F1C200s / MangoPi R3 from Zephyr (mangopi_r3/f1c200s)

fs mount littlefs /lfs
Successfully mounted littlefs at /lfs
fs ls /lfs
       9 dt_driver
      13 hello
      10 review_fix
      11 spi_ctx
       4 test
fs cat /lfs/review_fix
review_fix
fs write /lfs/dma_test 64 6d 61 5f 74 65 73 74
fs ls /lfs
       8 dma_test
       9 dt_driver
      13 hello
      10 review_fix
      11 spi_ctx
       4 test
fs cat /lfs/dma_test
dma_test
fs statvfs /lfs
bsize 16, frsize 65536, blocks 240, bfree 238

=== session 2: after kernel reboot cold -> FEL -> reflash ===
fs mount littlefs /lfs
Successfully mounted littlefs at /lfs
fs ls /lfs
       8 dma_test
       9 dt_driver
      13 hello
      10 review_fix
      11 spi_ctx
       4 test
fs cat /lfs/dma_test
dma_test
fs statvfs /lfs
bsize 16, frsize 65536, blocks 240, bfree 238

=== final build (CONFIG_SPI_SUNIV_DMA_TRACE=n), reflash ===
fs mount littlefs /lfs
Successfully mounted littlefs at /lfs
fs ls /lfs
       8 dma_test
       9 dt_driver
      13 hello
      10 review_fix
      11 spi_ctx
       4 test
fs cat /lfs/dma_test
dma_test
fs statvfs /lfs
bsize 16, frsize 65536, blocks 240, bfree 238
```

</details>

<details>
<summary>serial-tx.txt</summary>

```text
fs mount littlefs /lfs
Successfully mounted littlefs at /lfs
fs cat /lfs/dma_test
dma_test
fs write /lfs/tx_test 74 78 5f 74 65 73 74
fs ls /lfs
       8 dma_test
       9 dt_driver
      13 hello
      10 review_fix
      11 spi_ctx
       4 test
       7 tx_test
fs cat /lfs/tx_test
tx_test

=== after kernel reboot cold -> FEL -> reflash ===
fs mount littlefs /lfs
Successfully mounted littlefs at /lfs
fs cat /lfs/tx_test
tx_test
fs ls /lfs
       8 dma_test
       9 dt_driver
      13 hello
      10 review_fix
      11 spi_ctx
       4 test
       7 tx_test
```

</details>
