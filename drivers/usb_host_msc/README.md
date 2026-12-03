# usb_host_msc

MangoPi R3（F1C200s/suniv）USB 2.0 OTG **Host** 模式的 U 盘只读示例。
suniv MUSB 控制器切换到 A-device（host）角色，Zephyr USB Host 栈枚举
J2 上的 USB Mass Storage 设备；示例自带一个精简的 BOT/SCSI
（TEST UNIT READY / INQUIRY / READ CAPACITY(10) / READ(10)）host class
和只读 FAT16/FAT32 解析器。

> 状态（2026-12-03）：已在 Lichee Nano（F1C100s）上完成实机验证：
> SanDisk 128 GB USB 3.2 Gen1 U 盘以 High-Speed 枚举，BOT/SCSI
> INQUIRY、READ CAPACITY、READ(10)、FAT32 挂载、目录和文件读取
> （CRC32）全部通过；DAPLink 也以 HS 枚举。热插拔和会话丢失恢复
> （VBUSERROR 中断重设 SESSION + 可选 1 s 看门狗）已验证。详见下方
> “Lichee Nano 实测”。

## 板级接线与供电（必读）

原理图核对结果：

- J2 = OTG micro-USB：pin1 **VBUS 直连 VCCIN**，pin2 D-→USB_DM（SoC
  pin 68），pin3 D+→USB_DP（pin 69），pin4 **ID 悬空**，pin5 GND；
- J3 = console micro-USB，只接 CH340E（UART1）；不要和 J2 混淆；
- 板上没有 VBUS 开关、限流或 ID/VBUS 检测电路。Host 模式下 J2 的 5 V
  来自板子的 VCCIN 输入轨，由固件强制 A-device（ISCR FORCE_ID low +
  VBUS valid）。

因此实测时：

1. **不要用 J2 给板子供电的同时再在 J2 上接 U 盘**（J2 只有一个口）。
2. 用 J3（console USB）或独立 5 V 输入给板子供电，再从 J2 接 U 盘。
3. 上电、接 U 盘前先用万用表确认 J2 的 VBUS（pin1）对 GND 约为 5 V。
4. VBUS 无过流保护，建议使用低功耗 U 盘；异常发热立即断电。

## Lichee Nano 实测（2026-12-03）

板子：Lichee Pi Nano（F1C100s，32 MiB DRAM），UART0 PE0/PE1 115200，
5V 排针独立供电；OTG 口接 U 盘时由板子的 5V 轨提供 VBUS。

构建与运行：

```sh
west build -p always -b lichee_nano/f1c100s -d build/usb-host-nano \
    drivers/usb_host_msc
# FEL: xfel ddr f1c200s
#      xfel write 0x80000000 build/usb-host-nano/zephyr/zephyr.bin
#      xfel exec 0x80000000
```

枚举与容量（High-Speed，`speed 3`）：

```text
<inf> uhc_musb_suniv: port reset: POWER f0 DEVCTL 5d FRAME 001e speed 3
<inf> usbh_msc: bulk endpoints IN 0x81 (512) OUT 0x02 (512)
<inf> usbh_msc: INQUIRY:  USB  SanDisk 3.2Gen1 1.00
<inf> usbh_msc: READ CAPACITY: 240328704 blocks x 512 bytes = 120164352 KiB
```

FAT32 目录与文件读取：

```text
uart:~$ umsc mount
mounted FAT32 volume
uart:~$ umsc ls /
directory /:
D        0  DOCS
D        0  I386
F    34652  README.HTM
F  1314816  SETUP.EXE
...
uart:~$ umsc cat /WIN51
/WIN51: 10 bytes read, CRC32 54f64756
first 10 bytes: 57 69 6e 64 6f 77 73 20 0d 0a
uart:~$ umsc cat /AUTORUN.INF
/AUTORUN.INF: 110 bytes read, CRC32 014ab560
uart:~$ umsc cat /README.HTM
/README.HTM: 34652 bytes read, CRC32 95a85501
```

热插拔：U 盘拔出再插入时 `DEVCTL` 保持 0x5d，Host 栈自动移除并
重新枚举，`umsc mount` 可直接重新挂载。

总线供电设备插入时的 inrush 电流尖峰会让 MUSB A-device 产生
VBUSERROR 并清 SESSION（Linux `musb_handle_intr_vbuserr()` 有相同描述）。
驱动的 ISR 先按 Linux 的方式立即重设 SESSION，最多 3 次：

```text
<dbg> uhc_musb_suniv.musb_isr: VBUS error, re-arm session (retry left 2)
```

如果 VBUS 跌落持续、会话已经退回 B_IDLE（`DEVCTL` 0x98/0x80），
workqueue 会重锁 PHY host ID、脉冲 VBUS、重开 session 并重新枚举：

```text
<dbg> uhc_musb_suniv: host session lost, DEVCTL 80
<dbg> uhc_musb_suniv: restoring host session: DEVCTL 80
<inf> usbh_msc: mass storage device removed
<inf> uhc_musb_suniv: port reset: POWER f0 DEVCTL 5d FRAME 001e speed 3
→ SanDisk 重新枚举
```

静默丢失（没有 VBUSERROR 中断）由可选的 1 s 轮询兜底覆盖，见
`CONFIG_UHC_MUSB_SUNIV_SESSION_WATCHDOG`（默认关闭，本示例打开）。
强制 `DEVCTL=0x98` 实测约 1.5 s 内完成恢复和重新枚举。

## 软件结构

| 组件 | 说明 |
| --- | --- |
| UHC 驱动 | MUSB host PIO，控制/批量传输，根端口复位与速度检测 |
| Host MSC class | BOT + SCSI 只读，导出 `usbh_msc_*` API |
| FAT 读取 | `src/fat_read.c`：FAT16/FAT32、MBR/超级软盘、LFN、目录/文件读取 |
| 示例 | `src/main.c`：Host 栈启动、shell 命令 |

关键约束：

- Host/Device 共用同一个 MUSB 控制器和 PHY，`prj.conf` 显式设置
  `CONFIG_UDC_MUSB_SUNIV=n`；
- 会话恢复主路径是 VBUSERROR 中断重设 SESSION（最多 3 次）；可选的
  1 s 静默丢失看门狗由 `CONFIG_UHC_MUSB_SUNIV_SESSION_WATCHDOG=y`
  打开（驱动默认关闭），本示例的 `prj.conf` 已打开；
- 只实现只读 SCSI 命令，没有 WRITE(10)、格式化或分区操作；
- FAT 读取要求 U 盘逻辑块大小 512 字节，支持 FAT16/FAT32，不支持
  exFAT 和 FAT12（会在 `umsc mount` 报 `-ENOTSUP`）。

## 构建与刷入

```sh
cd zephyr-suniv-examples
west build -p always -b mangopi_r3/f1c200s -d build/usb-host \
    drivers/usb_host_msc
```

板子进入 FEL 后按 FEL RAM 方式加载
`build/usb-host/zephyr/zephyr.bin`（`xfel ddr f1c200s`、`xfel write
0x80000000 <bin>`、`xfel exec 0x80000000`），不写 SPI NOR。

## 串口验收步骤

1. 按上面的供电要求接好 J3 console 和 J2 U 盘，flash 后复位运行；
2. UART1 115200 应出现：

```text
<inf> usb_phy_suniv: acquired role 1: iscr 5202bc00
<inf> uhc_musb_suniv: MUSB host init, EPINFO 00 RAMINFO 00 ISCR 5202bc00 DEVCTL 98
<inf> uhc_musb_suniv: MUSB host enabled, POWER e0 DEVCTL 19
<inf> usb_host_msc_sample: USB host enabled; connect a FAT16/FAT32 U disk to J2
```

`DEVCTL=0x19` 的含义：BDEVICE 清零（A-device）、VBUS=3、SESSION=1。
`ISCR=0x5202bc00`：FORCE_ID=2（ID low）、FORCE_VBUS=3、VBUS_VALID_SRC=3。

3. 插入 U 盘后应出现连接/复位和 class 匹配日志：

```text
<inf> uhc_musb_suniv: port reset: POWER ... DEVCTL ... speed 1|2
<inf> usbh_msc: bulk endpoints IN 0x81 (64|512) OUT 0x02 (64|512)
<inf> usbh_msc: INQUIRY: <vendor> <product> <revision>
<inf> usbh_msc: READ CAPACITY: <N> blocks x 512 bytes = <size> KiB
```

4. shell 命令：

```text
umsc info            # INQUIRY 字符串、容量、FAT 类型
umsc mount           # 挂载 FAT16/FAT32
umsc ls /            # 根目录
umsc ls /DIR         # 子目录
umsc cat /FILE.TXT   # 读取文件并打印大小、CRC32、前 16 字节
umsc reset           # 重新发 BOT reset
```

无 U 盘时：

```text
uart:~$ umsc info
no mass storage device: -19
```

## 已知限制 / 未验证

- 已在 Lichee Nano 上验证 HS 枚举、BOT/SCSI、FAT32 目录/文件读取、
  热插拔和会话恢复；
- UHC 驱动目前是 PIO + 同步传输，未实现 DMA、等时/周期调度和外部
  hub 的 split 事务；直连 U 盘只用到控制 + bulk；
- 根端口进入 host 模式用 `DEVCTL.BDEVICE==0 && SESSION` 判定；有设备
  连接后该核会置 HM（实测 DEVCTL=0x5d），无设备时为 0；
- 连接时驱动先做一次端口复位确定 HS/FS 速度；Host 栈随后调用
  `uhc_bus_reset`，驱动只上报 RESETED（设备已处于默认状态，不再复位）；
- FAT 读取只支持 512 字节逻辑块、ASCII 文件名比较；不支持 exFAT、
  FAT12、非 ASCII 长文件名比较；
- 不支持其他 class（HID/CDC host）的枚举驱动；hub class 已编译，但
  未用真实 hub 验证下游设备；
- VBUS 由 VCCIN/5V 轨直接提供，无开关/限流；未做过流和长期压力测试。
