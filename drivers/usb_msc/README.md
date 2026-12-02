# usb_msc

MangoPi R3（F1C200s/suniv）USB 2.0 OTG device 模式的 Mass Storage 示例。
`allwinner,suniv-musb` UDC 驱动接入 Zephyr `device_next` USB 栈，暴露一个
由 **专用 4 MiB RAM disk** 支撑的 SCSI LUN。示例不挂载文件系统，也不访问
TF 卡、SPI NOR 或其他持久化介质；验证的是 MSC/BOT 的裸块路径。

> 状态：已在 MangoPi R3 上验证（2026-12-02）：High-Speed 枚举、宿主
> 4194304 字节容量、设备→宿主读回、宿主→设备写入均通过 CRC 校验。

## 设计

- RAM disk：`app.overlay` 中 `zephyr,ram-disk`，512 B × 8192 = 4 MiB，
  缓冲区在 `.bss`，每次复位后内容清空；
- LUN：`USBD_DEFINE_MSC_LUN(ram0, "RAM", "MangoPi", "R3 MSC RAM", "1.00")`，
  INQUIRY 显示 `MangoPi R3 MSC RAM`；
- 无文件系统：宿主看到的是可移动裸磁盘，磁盘管理可能提示“需要格式化”，
  **不要格式化**，示例直接按 LBA 读写；
- HS 与 FS 两套配置都会注册，高速链路可用时使用 512 字节 bulk 包。

## 构建

```sh
cd zephyr-suniv-examples
west build -p always -b mangopi_r3/f1c200s -d build/usb-msc \
    drivers/usb_msc
```

产物：`build/usb-msc/zephyr/zephyr.bin`。板子进入 FEL 后按 FEL RAM 方式
加载（`xfel ddr f1c200s && xfel write 0x80000000 <bin> && xfel exec
0x80000000`）；不写 SPI NOR。

## 板级接线

- J2 = OTG micro-USB：VBUS→VCCIN、D-→USB_DM、D+→USB_DP、ID 悬空；
- J3 = console micro-USB（CH340E，UART1），不要和 J2 混淆；
- 固件强制 B-device + VBUS valid，D+ 上拉在 UDC enable 时打开。

## 设备侧 shell

```text
msc info                 # 磁盘几何
msc fill <lba> <count>   # 写入测试模式：byte(i) = (i*37 + 11) & 0xff
msc crc <lba> <count>    # 读取并打印 CRC32
msc verify <lba> <count> # 与测试模式逐字节比较
```

## 宿主测试（Windows，只写本示例的 RAM disk）

非管理员不能打开 `\\.\PhysicalDriveN`（error 5），测试脚本以管理员身份
运行，并在写入前严格校验：

1. `Win32_DiskDrive` 中必须恰好有一个 `InterfaceType=USB`、
   `Model` 包含 `MangoPi R3 MSC RAM`、`Size=4194304` 的磁盘；
2. 打开 `\\.\PhysicalDriveN` 后再用 `IOCTL_DISK_GET_LENGTH_INFO` 确认
   长度等于 4194304；
3. 只操作测试 LBA（100..227 和 300..427），绝不写 LBA 0，也不碰其他磁盘。

测试模式与设备侧一致：`(offset*37 + 11) & 0xff`。

宿主侧证据：

```text
Disk 3 | Model=MangoPi R3 MSC RAM USB Device | Iface=USB | Size=4194304
VID=2FE3 PID=0002 speed=2 (high) bcdUSB=0200 mps0=64
```

设备→宿主（设备先 `msc fill 100 128`）：

```text
device: filled 128 sectors at LBA 100, CRC32 d632451a
host:   RESULT action=read lba=100 count=128 got=65536 pattern_match=True crc32=D632451A
```

宿主→设备（宿主写 LBA 300..427，共 65536 字节）：

```text
host:   RESULT action=write lba=300 count=128 wrote=65536 got=65536 pattern_match=True crc32=D632451A
device: 128 sectors at LBA 300 match the test pattern
device: 128 sectors at LBA 300, CRC32 d632451a
```

Linux 宿主也可用 `dd`/`hexdump` 对 `/dev/sdX` 做同样的 LBA 读写，但同样要
先按 VID/PID/容量确认设备，且只写测试范围。

## 已验证 / 未验证

- 编译：已验证，`build/usb-msc` 无 warning；
- 枚举/容量：**已验证**，Windows 识别 4 MiB 可移动磁盘，VID:PID =
  `2fe3:0002`，宿主报告 `speed=2 (high)`；
- 设备→宿主：**已验证**，64 KiB 读回 pattern match，CRC `D632451A`；
- 宿主→设备：**已验证**，64 KiB 写入后宿主读回一致，设备 `msc verify`
  通过、CRC `d632451a`；
- **FS 回归（2026-12-02，`build/usb-msc-fs`）**：强制
  `CONFIG_UDC_MUSB_SUNIV_HIGH_SPEED=n` / `CONFIG_USBD_MAX_SPEED_HIGH=n`，
  设备 `bus reset: POWER 40`；WSL/Linux `sysfs speed=12`（Full Speed），
  `8192 x 512` 块。宿主读 LBA 100（64 KiB）CRC `d632451a`、LBA 8191
  （最后一个 sector）CRC `ff1346db`，均 pattern match；LBA 0 CRC
  `b2aa7578` 与设备 `msc crc 0 1` 一致；宿主写 LBA 300（64 KiB）后
  宿主读回一致、设备 `msc verify 300 128` 通过、CRC `d632451a`；
- 未验证：真实 U 盘/文件系统挂载（本示例刻意不带文件系统）、大于 4 MiB
  的 RAM disk、异常/断开恢复。
