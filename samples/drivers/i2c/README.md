# i2c

TWI0（I2C0）中断驱动 controller 示例：`i2c_suniv` 使用每个 START/地址/字节的
硬件中断推进状态机，同步 API 与 Zephyr 原生 `i2c_transfer_cb()` 异步 API 共用
同一引擎。板上可测试器件是 NS2009 电阻触摸控制器（U6，7 位地址 `0x48`）。

## 硬件

- 控制器：TWI0，基址 `0x01c27000`，IRQ 7；
- 引脚：PD0 = TWI0_SDA、PD12 = TWI0_SCK，**复用功能 3**（PIO CFG 原始值
  3，即数据手册 “Multiplexing Function 3” 列），不是功能 2；
- 电平/上拉：3.3 V，R21/R22 10K 上拉到 VCC3V3；
- 器件：U6 NS2009，4 线电阻触摸控制器，7 位地址 `0x48`（A0 接地）；
- 总线速率：默认 100 kHz（`CLK_M=12`、`CLK_N=3`，CCR `0x63`），运行时
  可切换到 400 kHz；
- GT911 在 FPC6 连接器上，属于可选 LCD 面板，不假定板上实装；OV5640 同样
  是可选模块，未作为测试目标。

## 驱动模型

- 每个实例一份所有权信号量：`configure()`、同步/异步传输和
  `recover_bus()` 共用。传输进行中 `configure()` / `recover_bus()` 返回
  `-EBUSY`，不会并发改速率或复位控制器；
- 同步传输：取所有权 → 启动引擎 → 在 `sync_done` 上阻塞等待；完成路径
  唤醒后读取结果，再释放所有权；
- 异步传输：`i2c_transfer_cb()` 立即返回（忙时 `-EWOULDBLOCK`），
  消息和缓冲区在回调完成前必须保持有效；回调只调用一次；
- START、地址、写字节、读字节、重复 START、STOP 都由 IRQ 状态机推进；
- TWI 的 `INT_FLAG` 按手册写 **0** 清除；中断处理在写 DATA、切换 ACK
  或发 STOP 的同一次 CTL 写入中清 0，释放 SCL 并继续传输；
- 超时由 `k_work_delayable` 的空闲检测处理（每次事件刷新进度），超时或
  总线错误时在工作队列里执行最多 9 个恢复时钟、STOP、SRST 和 CCR 重编程，
  然后完成一次回调/唤醒；
- 使用 `I2C_DEVICE_DT_INST_DEFINE()` 注册设备，`CONFIG_I2C_STATS=y` 时
  由该宏分配并注册 `struct i2c_device_state` 统计状态。

## 测试命令

```text
device list
i2c_ns2009 5
i2c_nack
i2c_recover
i2c_async 256
i2c_async_busy
i2c_async_nack
i2c_long_read 128
i2c_multi
i2c_rates
i2c_stall
i2c_async_stall
i2c_stats
stats list
```

- `i2c_ns2009 [count]`：X/Y/Z1 命令 + 重复 START + 读 2 字节，多次读取并
  打印 min/max/span；NS2009 没有 ID/寄存器文件，命令只选择 ADC 输入；
- `i2c_nack`：只访问保留地址 `0x7f`，预期 NACK，然后恢复总线并再读
  NS2009；
- `i2c_async [len]`：异步长读，打印提交延迟、后台线程 tick 增量、回调次数
  和结果；要求提交在传输完成前返回，且期间其他线程继续运行；
- `i2c_async_busy`：异步长传输进行中调用 `configure()`、`recover_bus()`
  和第二次异步提交，预期分别返回 `-EBUSY`、`-EBUSY`、`-EWOULDBLOCK`；
- `i2c_async_nack`：异步访问保留地址 `0x7f`，验证 NACK 错误完成只回调
  一次（`-EIO`），随后恢复并再读 NS2009；
- `i2c_long_read [len]`：同步长读，验证逐字节 IRQ 路径；
- `i2c_multi`：写命令 + 两次读的 3 消息传输，验证消息边界和重复 START；
- `i2c_rates`：切到 400 kHz 读 5 次，再恢复 100 kHz；400 kHz 是否可靠取决于
  板级上拉和器件条件；
- `i2c_stall` / `i2c_async_stall`：用 LCR line-control 把 SCL 拉低，分别
  验证同步/异步超时恢复（预期 `-ETIMEDOUT`/`-116`，恢复后下一笔成功）；
- `i2c_stats`：执行一次同步读；随后 `stats list` 查看
  `transfer_call_count`、`message_count`、`bytes_read`、`bytes_written`。

长写没有加入测试：板上唯一确定实装的 I2C 器件是 NS2009，其写命令后的额外
字节行为未在资料中明确，按“不改变器件状态”原则只做只读长包测试。

## 验证状态（2026-12-01）

- **编译通过**：`west build -p always -b mangopi_r3/f1c200s -d build/i2c-irq
  samples/drivers/i2c` 无 warning；配置包含 `CONFIG_I2C_CALLBACK=y`、
  `CONFIG_I2C_STATS=y`、`CONFIG_STATS=y`、`CONFIG_STATS_SHELL=y`；ELF 中
  已分配 I2C device state 和统计状态；
- **上板通过**：FEL RAM 启动，SPI NOR 未写。完整串口记录见下方折叠块。

实测结果：

```text
device list                 → i2c@1c27000 (READY)
i2c_ns2009 5                → 5 轮 X/Y/Z1 全部成功
i2c_async 256               → submit ret=0 latency=6 us
                              async wait=0 callbacks=1 result=0
                              transfer=24549 us, worker ticks before=1 at done=2
i2c_async_busy              → during: configure=-16 recover=-16 second=-11
                              async wait=0 callbacks=1 result=0
                              after: configure=0
i2c_async_nack              → submit=0，callbacks=1，result=-5
                              recover=0，下一笔读=0
i2c_long_read 128           → 0
i2c_multi                   → 0（3 消息，read0=read1）
i2c_rates                   → 400 kHz configure=0，5/5 读成功，restore=0
i2c_nack                    → NACK -5，recover=0，下一笔读=0
i2c_recover                 → 0
i2c_stall                   → 同步超时 -116，recover=0，下一笔读=0
i2c_async_stall             → submit=0，callbacks=1，result=-116
                              recover=0，下一笔读=0
i2c_stats + stats list      → transfer_call_count=29, message_count=59,
                              bytes_read=186, bytes_written=29
```

统计值与本次命令序列逐项对应（15 次 NS2009 读 + 长读 + 多消息 + 5 次
400 kHz 读 + NACK/超时前后各一笔 + 异步 NACK 后的恢复读等），说明
`I2C_DEVICE_DT_INST_DEFINE()` 分配的统计状态和计数路径正常。

系统 tick 为 100 Hz，因此后台线程 `k_msleep(1)` 的实际粒度约 10 ms；
24.55 ms 的异步传输期间观察到 1 次 worker tick。更强的证据是提交延迟
6 µs 与整笔传输 24549 µs 的对比：提交在传输完成前约 24.5 ms 返回，且
回调恰好一次。

未覆盖项：长写（NS2009 写命令后的额外字节行为未明确，按只读原则不测）；
多主/总线竞争场景；400 kHz 已 5/5 通过，但信号裕量仍取决于板级上拉和
布线。上一轮轮询驱动也曾在同一硬件上验证引脚/mux/地址/器件协议；本示例
只保留上述中断引擎的实测记录。

<details>
<summary>完整串口记录（2026-12-01，FEL RAM 启动）</summary>

```text
*** Booting Zephyr OS build v4.5.0 ***
NS2009 test on i2c0 (0x48); commands: i2c_ns2009, i2c_nack, i2c_recover, i2c_async, i2c_async_busy, i2c_async_nack, i2c_long_read, i2c_multi, i2c_rates, i2c_stall, i2c_async_stall, i2c_stats
device list
devices:
- clock-controller (READY)
  DT node labels: cctl
- reset-controller (READY)
  DT node labels: rctl
- serial@1c25400 (READY)
  DT node labels: uart1
- boot-mailbox@7fe0 (READY)
  DT node labels: boot_mbox
- channel@2 (READY)
  DT node labels: timer2
- channel@1 (READY)
  DT node labels: timer1
- i2c@1c27000 (READY)
  DT node labels: i2c0
i2c_ns2009 5
NS2009 at 0x48 on i2c@1c27000, 5 reads
 1: X=2158 Y=2703 Z1=2800
 2: X=3237 Y=3434 Z1=3327
 3: X=3636 Y=3579 Z1=3628
 4: X=3566 Y=3751 Z1=3663
 5: X=3646 Y=3624 Z1=3395
X: min=2158 max=3646 span=1488 last=3646
Y: min=2703 max=3751 span=1048 last=3624
Z1: min=2800 max=3663 span=863 last=3395
i2c_async 256
submit ret=0 latency=6 us len=256
async wait=0 callbacks=1 result=0
transfer=24549 us worker ticks before=1 at done=2
i2c_async_busy
busy async submit -> 0
during transfer: configure=-16 recover=-16 second=-11
async wait=0 callbacks=1 result=0
after transfer: configure=0
i2c_async_nack
async NACK submit -> 0
async wait=0 callbacks=1 result=-5
recover -> 0, next read -> 0 X=2590
i2c_long_read 128
sync long read len=128 -> 0 first=92 30 ff ff
i2c_multi
multi-message -> 0 read0=8760 read1=8760
i2c_rates
configure 400 kHz -> 0
  400 kHz read 1: ret=0 X=2141
  400 kHz read 2: ret=0 X=2245
  400 kHz read 3: ret=0 X=2413
  400 kHz read 4: ret=0 X=2504
  400 kHz read 5: ret=0 X=2634
restore 100 kHz -> 0
i2c_nack
NACK probe 0x7f -> -5 (expected negative)
i2c_recover_bus -> 0
NS2009 X after NACK/recovery = 2394
i2c_recover
i2c_recover_bus -> 0
i2c_stall
stalled sync read -> -116 (expect -116)
recover -> 0, next read -> 0 X=2219
i2c_async_stall
stalled async submit -> 0
async wait=0 callbacks=1 result=-116
recover -> 0, next read -> 0 X=2230
i2c_stats
stats sample read -> 0 X=2249
run `stats list` to inspect transfer_call_count, message_count, bytes_read and bytes_written
stats list
Stats Group i2c@1c27000 (hdr addr: 0x80013800)
	bytes_read (offset: 24, addr: 0x80013818): 186
	bytes_written (offset: 28, addr: 0x8001381c): 29
	message_count (offset: 32, addr: 0x80013820): 59
	transfer_call_count (offset: 36, addr: 0x80013824): 29
```

</details>
