# usb_hid

MangoPi R3（F1C200s/suniv）USB 2.0 OTG device 模式的自定义 HID 示例。
设备枚举为非 boot 的 vendor-defined HID（Usage Page `0xFF00`，Usage
`0x01`），不使用 Report ID，只有三个 64 字节报告：

| 报告 | 传输方式 | 长度 |
| --- | --- | --- |
| Input | interrupt IN | 64 B |
| Output | interrupt OUT | 64 B |
| Feature | control pipe (GET/SET_REPORT) | 64 B |

设备把收到的每个 Feature/Output 报告原样作为 Input 报告回送，宿主可以
逐字节比较。示例不实现键盘/鼠标语义，不会向宿主注入键鼠操作。

> 状态：已在 MangoPi R3 上验证（2026-12-02）：High-Speed 枚举，
> Windows HID caps 为 `in=65 out=65 feature=65`（64 字节数据 + 1 字节
> report ID 前缀），SET_FEATURE→IN、OUTPUT→IN、GET_FEATURE 均一致。

## 报告描述符

```text
06 00 FF        Usage Page (Vendor 0xFF00)
09 01           Usage (0x01)
A1 01           Collection (Application)
  09 02 15 00 26 FF 00 75 08 95 40 81 02   Input  (64 B)
  09 03 15 00 26 FF 00 75 08 95 40 91 02   Output (64 B)
  09 04 15 00 26 FF 00 75 08 95 40 B1 02   Feature(64 B)
C0              End Collection
```

`app.overlay` 的 `zephyr,hid-device` 节点设置 `in-report-size = <64>`、
`out-report-size = <64>`，轮询间隔 1 ms；`protocol-code = "none"`。

## 构建

```sh
cd zephyr-suniv-examples
west build -p always -b mangopi_r3/f1c200s -d build/usb-hid \
    drivers/usb_hid
```

FEL RAM 加载 `build/usb-hid/zephyr/zephyr.bin`，不写 SPI NOR。

## 设备侧 shell

```text
hid status        # iface_ready、rx/tx 计数、最近报告类型和 CRC
hid send [seed]   # 主动发送一个 Input 报告：byte(i) = (i*37 + seed) & 0xff
```

设备日志会打印每次 `SET_REPORT` / `OUTPUT_REPORT` / `GET_REPORT` 的
类型、长度和 CRC32。

## 宿主测试（Windows，hid.dll）

用户态即可（不需要管理员）：

- 通过 `SetupDiGetClassDevs(GUID_DEVINTERFACE_HID)` 枚举，匹配
  `VID_2FE3&PID_0003`；
- `HidD_GetPreparsedData` + `HidP_GetCaps` 检查能力；
- `HidD_SetFeature` 发送 64 字节 Feature（缓冲区 65 字节，首字节为
  report ID 0），随后 `ReadFile` 读取 Input，比较 64 字节数据；
- `WriteFile` 发送 64 字节 Output（同样 65 字节缓冲），读取 Input 比较；
- `HidD_GetFeature` 读回最后一次 Feature 数据。

宿主证据：

```text
HID \\?\hid#vid_2fe3&pid_0003#...
VID=2FE3 PID=0003 version=0405
caps status=1114112 usagePage=FF00 usage=0001 in=65 out=65 feature=65
SET_FEATURE->IN got=65 match=True
OUTPUT->IN wrote=65 got=65 match=True
GET_FEATURE match_last_set=True
RESULT failures=0
```

设备侧同时记录：

```text
<inf> usb_hid_sample: SET_REPORT type 3 id 0 len 64 CRC32 ffbae609
<inf> usb_hid_sample: OUTPUT_REPORT len 64 CRC32 fa974d54
<inf> usb_hid_sample: GET_REPORT type 3 len 64
```

Feature 负载为 `byte(i) = (i*37 + 11) & 0xff`，Output 负载为
`byte(i) = (i*19 + 7) & 0xff`；设备 CRC 与宿主数据一致。

## 已验证 / 未验证

- 编译：已验证，`build/usb-hid` 无 warning；
- 枚举：**已验证**，Windows HID caps `FF00/0001`，三个报告长度均为
  65（64 数据 + report ID），宿主报告 `speed=2 (high)`；
- SET_REPORT/GET_FEATURE：**已验证**，64 字节数据一致；
- interrupt OUT→IN：**已验证**，64 字节数据一致；
- **FS 回归（2026-12-02，`build/usb-hid-fs`）**：强制
  `CONFIG_UDC_MUSB_SUNIV_HIGH_SPEED=n` / `CONFIG_USBD_MAX_SPEED_HIGH=n`，
  设备 `bus reset: POWER 40`；宿主报告 `speed=1 (full)`，caps 仍为
  `65/65/65`；SET_FEATURE→IN、OUTPUT→IN、GET_FEATURE 全部一致；
- **`hid send`（设备主动 IN）**：宿主先保持 HID 句柄并阻塞读，再执行
  `hid send 11`，宿主收到 64 字节数据，`match=True`、CRC `ffbae609`。
  注意：宿主没有打开/轮询 HID 时（Windows 可能已 suspend 总线），
  `hid_device_submit_report()` 会返回 `-1`，`hid status` 的 `errors`
  增加；测试时应先打开宿主侧句柄再 `hid send`；
- 未验证：报告 ID 非 0 的布局、多个 top-level collection、boot
  protocol（本示例明确不是键盘/鼠标）、大于 64 字节报告、Linux 宿主。
