# audio

Evlers Reel / MangoPi R3 的独立 WAV 音乐播放示例，不依赖 LVGL 或显示栈。
从 FAT 卷读取 16-bit PCM WAV，经内部 suniv codec DAC 播放：

- `/SD:`：TF/SD 卡（MangoPi R3 等有卡槽的板子），默认读写；
- `/USB:`：USB OTG 主机 U 盘（Evlers Reel，需 `usb_host.conf` + overlay）；
- `/DDR:`：可选的 DDR 内存盘，bench 测试用（无卡、无 U 盘时，见下文），默认读写。

USB 控制器在同一固件中只能二选一：`usb_host.conf` 选择 Host 角色读取 U 盘，
此时 `/SD:`（以及 `/DDR:`）为只读；`usb_msc.conf` 选择 Device MSC 角色，
执行 `usb_msc on` 后把 `/SD:`（启用 DDR bench 时还包括 `/DDR:`）导出给电脑
写入资源文件，执行 `usb_msc off` 停止共享后板端重新读写挂载。

Zephyr v4.5 没有内建 WAV/MP3 解码库，本示例自带轻量 RIFF/WAVE 头解析
（`src/wav.c`），只接受 16-bit PCM mono/stereo。suniv 内部 codec DAC 硬件
只支持 16-bit 数据，本示例不做 24/32-bit 或 float 到 16-bit 的转换；PCM
数据不经过任何转换直接送 DAC（bit-exact，适合做内部 codec 音质测试）。
MP3 需另接第三方解码器（如 Helix/minimp3），当前不支持。

## 代码结构

| 文件 | 职责 |
|---|---|
| `src/main.c` | 初始化存储，确认 codec 就绪，打印启动提示 |
| `src/shell.c` | 解析 `audio play`、`stop` 和 `status`，输出状态 |
| `src/player.c` | 串行处理播放请求，管理停止、资源释放和结果统计 |
| `src/source.c` | 准备可选 DDR 镜像，持有卷和文件，按块读取、循环及补零 |
| `src/wav.c` | 解析 RIFF/WAVE 头，校验 PCM 格式和数据范围 |
| `src/pcm_output.c` | 管理 PCM 环形缓冲、codec、DMA 回调和末尾排空 |

USB Host、设备端 MSC 和卷挂载由 [common/media](../../common/media) 统一管理。
播放器只在文件打开期间持有卷引用。PCM 输出通过读取回调获取数据，不依赖文件系统。

## 构建

### Evlers Reel — USB OTG U 盘

```sh
west build -p always -b evlers_reel/f1c100s \
    -d build/evlers-reel-audio \
    zephyr-suniv-examples/applications/audio -- \
    -DEXTRA_CONF_FILE=usb_host.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/evlers_reel_usb_host.overlay
```

`usb_host.conf` 打开 USB host（MUSB 主机控制器 + `USBH_MSC_CLASS` +
`USBH_MSC_DISK`）和 BQ24259 OTG 升压；自定义卷表为 `SD,USB`。Host 角色下
不支持 TF/DDR 写入：`/SD:` 与 `/USB:` 都以只读标志常驻挂载，`fs` shell 的
写操作返回 `-EROFS`。U 盘移除后后台线程会卸载旧挂载，重新识别后自动挂载
新盘。必须电池供电且 Type-C 口不能有外部 VBUS；U 盘走 Type-C OTG 转接头，
串口走独立的 CH343。支持 512 B 扇区的 FAT16/FAT32/exFAT。

Reel 启动后等待手动开启 Host。FEL 下载完成后保持电池和 CH343 连接，拔掉
连接电脑的 Type-C 数据线，再按下面的顺序操作。不要在升压期间接回电脑。

```text
usb on
# 用 OTG 转接头接入 U 盘，等串口打印 media: /USB: mounted (read-only)
usb
fs ls /USB:/
audio play /USB:/TEST.WAV
```

检测到外部输入时会拒绝启动。拔线后可以再次执行 `usb on`。重复执行
不会重启已工作的 Host。`usb` 和 `usb status` 只查询状态。
`otg=on` 表示芯片已进入升压模式，`usb-stack=ready` 表示控制器已启用。
`msc: no device` 表示尚无就绪的磁盘。若已列出磁盘型号和容量但仍显示
`/USB: not mounted`，等待挂载完成，持续失败时检查文件系统和扇区大小。

结束使用时先执行 `audio stop`，再执行 `usb off`。U 盘仍被占用时会返回
`-EBUSY`，不会强制卸载。成功后 `/USB:` 已卸载，Host 停止，Reel 释放升压。
接回电脑前请确认 `usb status` 显示 `otg=off`。再次使用 U 盘时执行 `usb on`。

### MangoPi R3 — TF 卡

```sh
west build -p always -b mangopi_r3/f1c200s \
    -d build/mangopi-r3-audio \
    zephyr-suniv-examples/applications/audio
```

基础 `prj.conf` 启用 FATFS + SDHC/SDMMC 磁盘、`CONFIG_FILE_SYSTEM_SHELL=y`
和公共媒体挂载模块；`/SD:` 以 `FS_MOUNT_FLAG_NO_FORMAT` 常驻挂载，默认读写
（不格式化卡），可用 `fs write` / `fs cp` 等方式写入测试文件（`fs write` 的数据
参数是十六进制字节，例如 `fs write /SD:/TEST.TXT 41 42`）；拔卡后会自动卸载，
插卡后重新挂载。只有选择 `usb_host.conf` 时 `/SD:` 才改为只读。

`boards/mangopi_r3_f1c200s.overlay` 打开内部 codec 节点（SoC dtsi 里默认
disabled）：MangoPi R3 的模拟输出 OUT-/OUT+/HPCOM 在 P1 排针 16–18 脚，板载
PAM8403 功放不需要使能脚，因此 overlay 不设 `amp-gpios`。

### USB MSC Device — 电脑写入 /SD: 与 /DDR:

```sh
# MangoPi R3，导出 TF 卡 /SD:
west build -p always -b mangopi_r3/f1c200s \
    -d build/mangopi-r3-audio-usbmsc \
    zephyr-suniv-examples/applications/audio -- \
    -DEXTRA_CONF_FILE=usb_msc.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/mangopi_r3_usb_device.overlay

# Evlers Reel 将板型和 overlay 换为 evlers_reel/f1c100s 与
# boards/evlers_reel_usb_device.overlay。
```

带 DDR bench 时可同时导出 `/SD:` 和 `/DDR:`：

```sh
west build -p always -b mangopi_r3/f1c200s \
    -d build/mangopi-r3-audio-ddr-usbmsc \
    zephyr-suniv-examples/applications/audio -- \
    -DEXTRA_CONF_FILE="usb_msc.conf;ddr_fat.conf" \
    -DEXTRA_DTC_OVERLAY_FILE="boards/mangopi_r3_usb_device.overlay;boards/ddr_fat.overlay" \
    -DAUDIO_DDR_FAT_DIR=$PWD/build/audio-ddr-wavs
```

需要从电脑写入文件时先在串口执行 `usb_msc on` 开启共享；电脑看到可移动
磁盘：LUN0 为 TF 卡（`/SD:`），构建了 DDR bench 时 LUN1 为 DDR 内存盘
（`/DDR:`）。直接用电脑复制 WAV 文件到对应盘，安全弹出/卸载后在串口执行
`usb_msc off` 停止共享并把卷重新以读写方式挂载回板端，随后用
`fs ls /SD:` / `fs ls /DDR:` 和 `audio play` 测试新文件。USB MSC 设备模式
共享期间（电脑作为 USB Host 已配置设备时），本地卷处于导出状态，
`audio play` 会返回 `-EBUSY`；`usb_msc status` 查看状态，`usb_msc on` /
`usb_msc off` 切换共享。PC 连接期间插入或更换 TF 卡时，后台线程会重新探测
介质并更新导出的 LUN。执行 `fs` shell 命令期间，后台线程会暂缓自动卸载或
导出，命令结束后再继续。USB Host（`usb_host.conf`）与 USB Device MSC
（`usb_msc.conf`）不能同时启用。

## 命令

```text
audio play <path> [loop]               # 异步开始播放，如 audio play /SD:/TEST.WAV
audio status                           # 当前文件、last_result 与 app/driver 计数器
audio stop                             # 停止并等待 worker 收尾（最长 3 s）
usb on | off | status                  # 开启、关闭或查询 USB Host
fs ls /                                # 列出已挂载卷（SD:、USB:、DDR:）
fs ls /SD:                             # 用 Zephyr fs shell 浏览卷内文件
usb_msc status                         # USB MSC 设备模式：共享状态与卷状态
usb_msc on                             # 开启共享，电脑可访问导出的卷
usb_msc off                            # 停止共享并重新本地挂载
```

`usb_msc` 命令只在 `usb_msc.conf` 构建中提供；默认和 USB Host 构建没有该命令。

## 音量与静音

`prj.conf` 启用 `CONFIG_AUDIO_CODEC_SHELL=y`，可在 shell 中通过 `codec` 命令
实时调节内部 codec（当前设备名为 `codec@1c23c00`，可用 `device list` 确认）：

```text
codec set_prop codec@1c23c00 volume all 30    # 音量 0..100
codec set_prop codec@1c23c00 volume all 50    # 上电默认值
codec set_prop codec@1c23c00 volume all 80
codec set_prop codec@1c23c00 volume all 100
codec set_prop codec@1c23c00 mute all 1       # 静音
codec set_prop codec@1c23c00 mute all 0       # 取消静音
```

- 音量范围为 `0..100`，驱动上电默认 `50`（`CONFIG_CODEC_SUNIV_DEFAULT_VOLUME`）；
  修改立即生效，`audio play` 不会重置已设置的音量或静音状态。
- 重启/复位后恢复驱动默认音量 `50`。
- DAC 数字衰减由 `CONFIG_CODEC_SUNIV_DAC_DVOL` 配置（0..63，默认 0 即 0 dB，
  每步约 1.16 dB，63 约 -73 dB）。数字衰减会要求更大的模拟 HP 音量，低音量下
  底噪更明显，因此默认保持 0。
- `codec` shell 在 codec 启动后也可调整，无需停止播放。

## 说明

- 播放线程把 WAV 数据直接读入 Zephyr 环形缓冲（8 × 4 KiB）。每次读取完成后
  一起发布数据和末块标志。文件读取期间不持有输出锁。
- 预填完成或读到末块时启动 codec，先提交两个 DMA 块。系统工作队列中的
  `tx_done` 回调继续补块。存储供数不及时以静音维持输出，累计欠载次数。
  缓冲已满或等待排空时，播放线程通过条件变量等待 DMA 进展、停止或错误通知。
- `audio play` 提交请求后立即返回。每个文件按自身采样率和声道配置 codec，
  不做重采样。`audio stop` 请求停止并等待清理，超时后可用 `audio status`
  查看是否已回到 `idle`。
- 卷由公共媒体模块常驻挂载，播放只打开/关闭文件并持有卷引用，结束不会卸载
  卷。`/SD:` 和 `/DDR:` 默认读写，USB Host 配置下只读；USB MSC 设备模式下
  共享给电脑期间本地卷卸载，停止共享或拔出 USB 后同步并重新挂载。后台线程
  定期校验介质并处理拔卡、U 盘移除/更换后的卸载与重新挂载。
  预读/播放中遇到文件提前 EOF 或声明数据长度超过文件大小按截断
  错误处理，不会补零当作正常结束；只有合法末块不足 4 KiB 时补零。
- 自然结束会等待所有已成功提交的 DMA 块（含预填和静音块）完成；ring 已满或
  自然结束等待 DMA 回调期间若超过 `4 × 块时长 + 1 s` 无进展，按超时失败处理
  并终止输出。`audio status` 的 `app: blocks` 统计成功提交的块数
  （含补静音块），`app: underruns` 是播放途中 ring 补块不及的次数，正常应为
  0；`driver: tx_underrun / tx_err` 在自然播完时会各 +2/+1（尾部 DMA 停止后
  FIFO 欠载标志），属于收尾统计，不是中途断流。
- 播放结束打印 `done`、`stopped` 或 `failed` 及毫秒数、块数和错误计数；
  读取、TX 提交、DMA 回调或停止的首个错误保留到 `last_result`（`done`/`stopped` 为 0，
  失败为负错误码）。失败后可重新执行 `audio play`。

## 支持的 WAV 格式

本示例不是通用 WAV 播放器，只支持 **16-bit PCM** WAV（suniv 内部 codec DAC
硬件只接受 16-bit 数据）。24-bit、32-bit PCM、32-bit float 以及压缩 WAV 均不支持，
播放线程会将 `last_result` 设为 `-ENOTSUP`（错误码 `-134`），请先转换为 16-bit PCM：

- PCM（format tag 1，或 0xFFFE 且完整子格式 GUID 为 PCM）、16-bit、单声道或
  双声道；
- 采样率须在 suniv codec 支持范围内：8k / 11.025k / 12k / 16k / 22.05k /
  24k / 32k / 44.1k / 48k / 88.2k / 96k / 176.4k / 192k；
- 非 16-bit 或其它采样率请先转换：

```sh
ffmpeg -i in.wav -c:a pcm_s16le -ar 48000 -ac 2 out.wav
```

## 测试素材工具

- `tools/gen_test_wav.py --out DIR`：生成测试 WAV（1 kHz@48k/44.1k/16k mono、
  20–20k 扫频、左 440/右 880 Hz 声道识别、5 s 静音）；
- `tools/trim_wav.py SRC DST START_SECONDS SECONDS`：从 PCM16 WAV 截取片段；
- `tools/gen_fat16_image.py --out IMG --size-mb N files...`：纯 Python 生成
  FAT16 镜像（8.3 文件名，不依赖 mkfs.vfat/mtools）。

## DDR FAT bench 变体（无卡/无 U 盘时）

把一批 WAV 打成 8 MiB FAT16 镜像，链进固件 `.rodata`（CMake 变量
`AUDIO_DDR_FAT_DIR` 指定 WAV 目录，每次构建自动重新生成），启动时拷到 DDR
`0x81000000`（`boards/ddr_fat.overlay` 的 `memory@81000000` 节点），然后
像普通卷一样在启动时以读写常驻挂载为 `/DDR:`（可用 `fs` shell 或 USB MSC 写入）：

```sh
west build -p always -b evlers_reel/f1c100s \
    -d build/evlers-reel-audio-ddr \
    zephyr-suniv-examples/applications/audio -- \
    -DEXTRA_CONF_FILE=ddr_fat.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/ddr_fat.overlay \
    -DAUDIO_DDR_FAT_DIR=$PWD/build/audio-ddr-wavs
```

- 0x81000000 起 8 MiB 在 32 MiB（F1C100s）和 64 MiB（F1C200s）上都在 Zephyr
  镜像之后，不要和占用该地址的功能同时使用；
- `ddr_fat.conf` 的自定义挂载点列表为 `"SD,DDR"`（保留 `/SD:`）；
- 镜像大小由 `-DAUDIO_DDR_FAT_SIZE_MB` 调整（默认 8），ramdisk 的
  `sector-count` 需同步改 overlay（512 × 16384 = 8 MiB）；
- 换素材后需重新构建镜像并重新装载固件；也可以保留任意种子镜像，启动后通过
  USB MSC 设备模式直接把 WAV 写入 `/DDR:`，内容在复位/掉电后丢失。
