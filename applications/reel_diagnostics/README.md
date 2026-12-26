# reel_diagnostics

通过 Reel 的 480×800 LVGL 触控界面或 `reel` 串口命令检查显示、GT911、音频、存储、PMIC 和总线。
`reel selftest` 会跳过未就绪的设备。ESP32-C3、CVBS 和 CSI 暂不支持。

## 代码结构

[main.c](src/main.c) 初始化诊断后端和 USB。触控界面与串口命令共用
[reel_backend.h](include/reel_backend.h) 声明的外设接口。

```text
reel_diagnostics/
├── ui/                     # LVGL 页面、控件和页面导航
├── include/reel_backend.h  # 诊断接口和数据类型
└── src/
    ├── reel_cli.c          # reel 串口命令
    ├── reel_ui_zephyr.c    # 在 Zephyr 上运行界面
    ├── reel_ui_actions.c   # 处理界面发出的测试命令
    ├── reel_ui_snapshot.c  # 采集页面显示的设备状态
    └── reel_backend.c      # 设备初始化和自检调度
```

排查具体外设时，从对应实现读起，例如 [音频](src/reel_audio.c)、
[电源](src/reel_pmic.c) 和 [USB 存储](src/reel_usb_storage.c)。

## 构建

默认镜像启用 USB MSC，初始介质为 SPI NOR。运行时可切换到 TF 卡。

```sh
west build -p always -b evlers_reel/f1c100s \
    -d build/reel_diagnostics \
    zephyr-suniv-examples/applications/reel_diagnostics
```

如需启动时选择 TF 卡或改用 USB Host，选择以下一种配置。

```sh
# USB 设备，默认选择 TF 卡
west build -p always -b evlers_reel/f1c100s \
    -d build/reel_diagnostics_usbdev_tf \
    zephyr-suniv-examples/applications/reel_diagnostics -- \
    -DEXTRA_CONF_FILE=usb_device.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/usb_device.overlay \
    -DCONFIG_REEL_USB_STORAGE_MEDIA_TF=y

# USB Host，枚举 U 盘并读取首块
west build -p always -b evlers_reel/f1c100s \
    -d build/reel_diagnostics_usbhost \
    zephyr-suniv-examples/applications/reel_diagnostics -- \
    -DEXTRA_CONF_FILE=usb_host.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/usb_host.overlay
```

需要纯串口操作时，构建时加 `-DCONFIG_REEL_DIAGNOSTICS_UI=n`（放在 `--` 后）。
界面启用时，`reel display fill`、`bars` 和 `blank` 返回 `-EBUSY`。

## 共享存储

USB 设备模式每次只共享一个卷。SPI NOR 使用从 `0x900000` 开始的 7 MiB 数据分区
（`/NAND:`），TF 卡对应 `/SD:`。电脑和本地不能同时访问该卷。

1. 关闭本地文件，在「USB → 设备」中选择「SPI NOR」或「TF 卡」。
2. 点「检查介质」确认容量，再点「开启共享」。串口可用 `reel usb info` 查看状态。
3. 文件操作完成后，先在电脑上安全弹出，再点「停止共享」。更换介质前也要停止共享。

**格式化会清除所选介质的数据。** 若提示 `no FAT volume`，先确认介质并备份旧文件。
旧 LittleFS 分区无法直接挂载为 FAT。示例不会自动格式化，只有明确执行
`reel usb format confirm` 才会创建 FAT 卷。

## 命令

仅靠电池供电时，执行 `reel pmic batfet off` 会使板子断电。

```text
reel status
reel selftest
reel display info|stats|read|bars|fill <r> <g> <b>|brightness <n>|blank <on|off>
reel backlight info|brightness <n>
reel touch status|watch [seconds]
reel audio info|tone [freq] [ms]|loopback [ms]
reel storage nor info|test|read <offset> [len]
reel storage tf info|test|read <sector>
reel usb info
reel usb mount | unmount
reel usb select <nor|tf>
reel usb disconnect | connect
reel usb power on|off
reel video csi|cvbs
reel esp32
reel bus uart2|i2c scan|dma [bytes]|gpio
reel pmic status|regs|fault|rails|otg
reel pmic charge <on|off>
reel pmic batfet [on|off]
reel pmic charger selftest
reel pmic fg info|regs|selftest|poll [count] [interval-ms]
```

- `reel pmic fault` 读取 REG09 并清除硬件锁存。
- `CONFIG_CHARGER_BQ24259_READ_ONLY` 下 BQ24259 写操作返回 `-EROFS`。
- `reel pmic policy <名称> <值>`、`reel pmic boost_limit [1000000|1500000]`、
  `reel pmic rail <DC1|DC2|DC3|LDO> <mV>` 分别设置充电策略、OTG 限流和
  EA3056 输出。

## 配置

| Kconfig | 默认值 | 用途 |
| --- | --- | --- |
| `CONFIG_REEL_AUDIO_DEFAULT_VOLUME` | 60% | 初始播放音量 |
| `CONFIG_REEL_AUDIO_LOOP_MAX_VOLUME` | 75% | 回环最大模拟音量 |
| `CONFIG_REEL_AUDIO_LOOP_GAIN` | 8 | 回环 PCM 增益 |
| `CONFIG_REEL_AUDIO_LOOP_PEAK_LIMIT` | 8192 | 扬声器 PCM 峰值上限 |
| `CONFIG_REEL_AUDIO_LOOP_UI_DURATION_MS` | 10000 | 界面回环时长 |
| `CONFIG_REEL_OTG_MIN_BATTERY_MV` | 3400 | OTG 测试最低电池电压 |

MAX17055 的空/恢复电压来自板级设备树；EA3056 四路电源轨为 `always-on`，
诊断页只读取设定值和使能门控。OTG 测试需电池电量充足并断开外部 VBUS，
测试自动结束并关闭升压。
