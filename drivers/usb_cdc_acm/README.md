# usb_cdc_acm

MangoPi R3（F1C200s/suniv）USB 2.0 OTG device 模式 CDC ACM 回环示例。
`allwinner,suniv-musb` UDC 驱动接入 Zephyr `device_next` USB 栈，宿主打开
虚拟串口后设备发送 banner，并把收到的每个字节原样回传，用于验证枚举、
控制传输、bulk IN 和 bulk OUT。

> 状态：已在 MangoPi R3 上验证（2026-12-01 FS，2026-12-02 HS）：
> 枚举为 `2fe3:0001` CDC ACM（Windows COM20）。High-Speed 模式下宿主
> USB hub 报告 `speed=2 (high)`、`bcdUSB=0200`、`mps0=64`，4096 字节
> payload 回环 `match=True`；强制 FS 构建则报告 `speed=1 (full)`。
> 设备侧 `DTR asserted` / `RX ... echoed ...` 日志确认双向传输。

## 硬件

- SoC USB_DP / USB_DM 是 F1C200s 的专用引脚（pin 69 / 68），不经过 PIO
  复用；
- 板上 J2 是 USB OTG 的 micro-USB 座：VBUS 接 `VCCIN`，D-/D+ 接
  `USB_DM`/`USB_DP`，**ID 悬空**，GND 正常；
- SoC 的 `VCC_USB`（pin 67）由 3.3 V 供电，1 µF 去耦；
- 板上 J3 是另一个 micro-USB 座，只接 CH340E（UART1 console），不要和
  J2 混淆；
- 因为 ID 和 VBUS 检测都没有接到 SoC，PHY 驱动必须强制 B-device 角色
  并把 VBUS 报告为有效。

USB 控制器和 PHY：

| 项目 | 值 |
| --- | --- |
| MUSB 控制器 | `0x01c13000`，IRQ 26 |
| PHY glue | `0x01c13400`（ISCR +0x00，CSR +0x10） |
| USB FIFO RAM 重映射 | SRAM controller `0x01c00004`，bits[1:0] = `01` |
| OTG 总线时钟/复位 | CCU `0x060` bit 24 / `0x2c0` bit 24 |
| USB PHY 时钟/复位 | CCU `0x0cc` bit 1 / `0x0cc` bit 0 |
| FIFO 分配 | EP0 64 B 共享；EP1–EP3 各 256 B TX + 256 B RX，共 1600 B |

1600 B 的 FIFO 分配保持在数据手册的 2 KiB FIFO 范围内；在 FIFO 大小
未实测确认前，不假设更大的映射。

## 驱动与 devicetree

- `allwinner,suniv-musb`：Zephyr UDC（`usb/device_next`）驱动，full-speed，
  endpoint 0 + 3 组可配置 IN/OUT endpoint；
- `allwinner,suniv-usb-phy`：USB PHY 时钟/复位、SRAM remap、PHY tuning，
  以及强制 ID=device、VBUS valid；D+ 上拉在 UDC enable 时才打开；
- SoC dtsi 中的 `usb_otg`/`usb_phy` 节点默认 `status = "disabled"`，由
  sample 的 `app.overlay` 打开，并在控制器下挂
  `zephyr,cdc-acm-uart` 子节点。

## 构建

```sh
cd zephyr-suniv-examples
west build -p always -b mangopi_r3/f1c200s -d build/usb \
    drivers/usb_cdc_acm
```

产物在 `build/usb/zephyr/zephyr.bin` / `zephyr.img`。

## 测试方法

用现有的 FEL 烧录流程载入 `build/usb/zephyr/zephyr.bin`，再从 UART1
（115200 8N1）确认启动：

设备侧日志应出现：

```text
USB CDC ACM enabled, waiting for DTR
```

Linux 宿主侧（J2 接到宿主的 USB 口，注意不是 J3 console 口）：

```sh
dmesg | tail
ls -l /dev/ttyACM0
stty -F /dev/ttyACM0 raw -echo
cat /dev/ttyACM0 &
printf 'hello mango\r\n' > /dev/ttyACM0
```

设备侧 `DTR asserted, starting echo` 之后，宿主 `cat` 应看到：

```text
MangoPi R3 USB CDC ACM ready
hello mango
```

`hello mango` 是设备回传的 bulk OUT → bulk IN 数据；设备日志会周期性打印：

```text
RX N bytes, echoed N bytes
```

测试结束后可用 `kernel reboot cold` 让板子回到 FEL；J2 拔插前先确认宿主
没有正在使用该串口。

## 实测结果（2026-12-01）

构建：真实适配模块 `west build -p always -b mangopi_r3/f1c200s \
-d build/usb drivers/usb_cdc_acm`，无 warning。

FEL RAM 刷入后，UART1 关键日志（SETUP/address 行需要把
`CONFIG_UDC_MUSB_SUNIV_LOG_LEVEL_DBG` 临时打开；最终 `prj.conf` 使用
INF，只保留初始化日志和示例自己的 DTR/RX 日志）：

```text
<inf> usb_phy_suniv: sram remap 70000001 -> 70000001
<inf> udc_musb_suniv: MUSB EPINFO 00 RAMINFO 00
<inf> usb_phy_suniv: connected: iscr 5303fc00
<inf> udc_musb_suniv: MUSB POWER 50 DEVCTL 99 IS 00 IE 07 TXIE 0001
<inf> usb_cdc_acm_sample: USB CDC ACM enabled, waiting for DTR
<inf> udc_musb_suniv: SETUP 80 06 0100 0000 0040   # GET_DESCRIPTOR(device)
<inf> udc_musb_suniv: SETUP 00 05 003d 0000 0000   # SET_ADDRESS
<inf> udc_musb_suniv: address 61 applied
<inf> udc_musb_suniv: SETUP 00 09 0001 0000 0000   # SET_CONFIGURATION
```

宿主 Windows 侧（`usbipd list`，OTG J2 在 busid 1-1）：

```text
1-1    2fe3:0001  USB 串行设备 (COM20)  Not shared
```

宿主通过 COM20 打开串口并拉 DTR，发送 1200 字节 `"0123456789" * 120`：

```text
BANNER_LEN=32
BANNER=
MangoPi R3 USB CDC ACM ready

RX_TOTAL_LEN=1200
ECHO_MATCH=True
RX_PREFIX=012345678901234567890123456789012345678901234567890123456789
```

设备侧同时记录：

```text
<inf> usb_cdc_acm_sample: Host baudrate 115200
<inf> usb_cdc_acm_sample: DTR asserted, starting echo
<inf> usb_cdc_acm_sample: RX 1024 bytes, echoed 1056 bytes
```

`1056 = 1024 payload + 32 banner`；宿主最终收到完整 1200 字节回显，
`ECHO_MATCH=True`，即 bulk OUT 和 bulk IN 双向都通过。

## 已验证 / 未验证

- 编译：已验证，`build/usb`（FS 回归用 `build/usb-fs`）和
  `build/usb-hs` 均通过，无 warning；
- 板上枚举（HS）：**已验证**，宿主 USB hub IOCTL 报告
  `speed=2 (high)`、`bcdUSB=0200`、`bMaxPacketSize0=64`；
- 双向传输（HS）：**已验证**，banner + 4096 字节回环 `match=True`；
- FS 回归：**已验证**，强制
  `CONFIG_UDC_MUSB_SUNIV_HIGH_SPEED=n` /
  `CONFIG_USBD_MAX_SPEED_HIGH=n` 的构建，宿主报告
  `speed=1 (full)`，4096 字节回环一致；
- 其他模式/特性：
  - USB host 模式：不在本示例范围，见
    `drivers/usb_host_msc`；
  - FS hub 回退：没有物理 FS hub，未做“HS 设备经 FS hub 回退”实测；
  - isochronous：未测试；
  - MSC/HID：见各自的独立示例。

## High-Speed 实测（2026-12-02）

设备侧（`build/usb-hs`）：

```text
<inf> usb_phy_suniv: acquired role 0: iscr 5302fc00
<inf> udc_musb_suniv: MUSB POWER 70 DEVCTL 99 IS 00 IE 07 TXIE 0001
<inf> udc_musb_suniv: bus reset: POWER 70 DEVCTL 99
```

`POWER=0x70` = SOFTCONN | HSENAB | HSMODE，说明控制器 chirp 后进入 HS。
宿主 Windows 用 `IOCTL_USB_GET_NODE_INFORMATION` /
`IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX`
（`0x00220408` / `0x00220448`，注意这些结构体是 packed 布局）读取
根 hub 端口：

```text
VID=2FE3 PID=0001 speed=2 (high) bcdUSB=0200 mps0=64 status=DeviceConnected
```

这不是只读 bcdUSB 或吞吐估算：`Speed=2` 是宿主 USB hub 驱动的实际
协商速率。随后 COM20 的 4096 字节回环：

```text
banner=<CR><LF>MangoPi R3 USB CDC ACM ready<CR><LF>
sent=4096 recv=4096 match=True elapsed_ms=8
```

FS 回归构建（关闭 UDC HS 与 `USBD_MAX_SPEED_HIGH`）：

```text
<inf> udc_musb_suniv: bus reset: POWER 40 DEVCTL 99   # HSMODE=0
host: VID=2FE3 PID=0001 speed=1 (full)
banner=... sent=4096 recv=4096 match=True
```

没有物理 FS hub，因此“HS 设备接到 FS hub 后回退”的场景未实测。

实现注意：FEL BROM 可能把 D+ 上拉留在使能状态，驱动在 init 时对
OTG/PHY 做复位脉冲，并在 connect 时先断开 D+ 10 ms 再连接，确保从
FEL 切到应用后宿主重新枚举。EP0 status 阶段按 MUSB 的 DATAEND 语义
处理（DATAEND 置位期间忽略 EP0 事件，清零后才完成 status buffer），
SET_ADDRESS 在 status 完成时写入 FADDR。
