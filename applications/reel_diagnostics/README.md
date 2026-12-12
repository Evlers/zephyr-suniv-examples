# reel_diagnostics

Evlers Reel（F1C100S）硬件诊断应用，提供 480×800 LVGL 触控界面和 `reel` 串口命令。
界面与命令共用 `include/reel_backend.h`，自检、试音和存储访问在独立线程执行。

## 构建

基础镜像（显示/背光、触摸、音频、NOR、TF、PMIC、TWI0、DMA、GPIO）：

```sh
west build -p always -b evlers_reel/f1c100s \
    -d build/reel_diagnostics \
    zephyr-suniv-examples/applications/reel_diagnostics
```

默认镜像使用 USB Device Mass Storage，启动时选择 SPI NOR 的 storage 分区。
可以在设备页切换到 TF 卡。USB Host 使用独立配置。

```sh
# device, SPI NOR storage partition (default)
west build -p always -b evlers_reel/f1c100s \
    -d build/reel_diagnostics_usbdev \
    zephyr-suniv-examples/applications/reel_diagnostics -- \
    -DEXTRA_CONF_FILE=usb_device.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/usb_device.overlay

# device, select TF on boot
west build -p always -b evlers_reel/f1c100s \
    -d build/reel_diagnostics_usbdev_tf \
    zephyr-suniv-examples/applications/reel_diagnostics -- \
    -DEXTRA_CONF_FILE=usb_device.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/usb_device.overlay \
    -DCONFIG_REEL_USB_STORAGE_MEDIA_TF=y

# host
west build -p always -b evlers_reel/f1c100s \
    -d build/reel_diagnostics_usbhost \
    zephyr-suniv-examples/applications/reel_diagnostics -- \
    -DEXTRA_CONF_FILE=usb_host.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/usb_host.overlay
```

## USB Mass Storage

USB Device 只向电脑导出一个介质。SPI NOR 使用 FAT 数据分区
（0x900000，7 MiB），TF 卡使用 SDMMC。以下配置仅指定启动时的默认介质。

- REEL_USB_STORAGE_MEDIA_NOR（默认）：SPI NOR。
- REEL_USB_STORAGE_MEDIA_TF：TF 卡。

在 LVGL 的「USB → 设备」点选「SPI NOR」或「TF 卡」。板端关闭正在使用的
本地文件后再切换。切换会卸载当前卷并尝试挂载所选介质的 FAT 卷。
电脑正在访问时，先在电脑上安全弹出，再点「停止共享」。
切换介质后可点「开启共享」，使电脑重新枚举并访问所选介质。
「检查介质」核对介质及容量。串口可用 `reel usb info` 查询状态。
FAT 支持长文件名。SPI NOR 写入按 64 KiB 擦除块提交。
本地 FAT 挂载与电脑访问互斥。停止共享后，板端同步缓存并重新挂载所选卷。
文件的板端挂载路径为 SPI NOR 的 /NAND: 或 TF 卡的 /SD:。

**不会自动格式化。** 挂载固定使用 `FS_MOUNT_FLAG_NO_FORMAT`；没有 FAT 卷时
`reel usb mount` 返回 `-ENODEV`，`reel usb info` 提示
`no FAT volume`。格式化是破坏性操作，只有显式
执行 `reel usb format confirm` 才会擦除并创建 FAT。没有主机连接时也可以先用
`reel usb disconnect` 断开电脑，本地格式化后再 `reel usb connect` 重新枚举。

原来的 `storage` 分区是 LittleFS/裸数据时，电脑会显示未格式化，本地挂载也会
返回 `-ENODEV`。迁移前先用 `reel storage nor read` 或其他方式备份；确认可以
丢弃后，在本地执行 `reel usb format confirm`，或在电脑上由用户手动格式化。
禁止在挂载失败时自动格式化。

`EXTRA_CONF_FILE` 和 `EXTRA_DTC_OVERLAY_FILE` 的相对路径以应用目录为基准。
需要全屏写入、blank 或纯串口调试时，追加 `-- -DCONFIG_REEL_DIAGNOSTICS_UI=n`；
开启 UI 时 `reel display fill|bars|blank` 返回 `-EBUSY`。

## 命令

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
reel usb format confirm
reel usb power on|off
reel video csi|cvbs
reel esp32
reel bus uart2|i2c scan|dma [bytes]|gpio
reel pmic status|regs|fault|rails|otg|batfet [on|off]
reel pmic charger selftest
reel pmic fg info|regs|selftest|poll [count] [interval-ms]
reel hang
```

- `reel hang` 关中断后死循环，用于验证看门狗闭环：应用停止 ping，共享喂狗
  模块约 10 s 后让 wdt0 复位 SoC，bootloader 重新启动 NOR 镜像。串口日志见
  `.claude/records/2026-12-11-watchdog/`。
- 看门狗由 `common/app_watchdog.c` 统一管理：10 s 超时，系统 workqueue
  每 1 s 检查一次，最近 3 s 内有 `app_watchdog_ping()` 才喂狗。UI 构建从
  LVGL tick ping；无 UI 或 UI 初始化失败时由 main 循环 ping。不要另起
  无条件喂狗的独立线程。

- `reel pmic fault` 读取 REG09 并清除硬件锁存。
- `CONFIG_CHARGER_BQ24259_READ_ONLY` 下所有写操作返回 `-EROFS`。
- `reel pmic policy <名称> <值>`、`reel pmic boost_limit [1000000|1500000]`、
  `reel pmic rail <DC1|DC2|DC3|LDO> <mV>` 分别设置充电策略、OTG 限流和
  EA3056 输出。

## 能力

- 显示/背光、GT911 触摸（0x5D）、48 kHz 音频试音与回环
- SPI NOR、TF 卡只读检查
- USB Device MSC 导出 SPI NOR FAT 数据分区或 TF 卡，Host 镜像支持 U 盘枚举和首块读取
- BQ24259 充电/OTG/BATFET、MAX17055 电量计、EA3056 四路电源
- TWI0 扫描、DMA 内存复制、GPIO bank 状态
- ESP32-C3、CVBS、CSI 目前为 `unsupported`

能力按 `device_is_ready()` 实时判断；未就绪项在自检中 `SKIP`，不会报 `PASS`。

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
