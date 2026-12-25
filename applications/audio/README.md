# audio

Evlers Reel / MangoPi R3 的独立 WAV 和 MP3 播放示例，不依赖 LVGL 或显示栈。
播放线程从 FAT 卷读取文件，按目标格式转换 WAV 或 MP3 解码数据，由内部 codec 通过 DMA 输出。

| 存储方式 | 路径 | 用法 |
|---|---|---|
| TF 卡 | `/SD:` | 默认本地读写。USB MSC 设备模式可将卡共享给电脑 |
| U 盘 | `/USB:` | USB Host 模式只读，TF 卡也以只读方式挂载 |

USB Host 和 USB MSC 设备模式使用同一个控制器，构建时选择其中一种。

## 代码结构

| 文件 | 职责 |
|---|---|
| `src/main.c` | 初始化存储，确认 codec 就绪，打印启动提示 |
| `src/shell.c` | 解析 `audio play`、`stop` 和 `status`，输出状态 |
| `src/player.c` | 串行处理播放请求，管理停止、资源释放和结果统计 |
| `src/source.c` | 持有卷和文件，选择格式，按块读取、转换、循环及补零 |
| `src/pcm_output.c` | 管理 PCM 环形缓冲、codec、DMA 回调和末尾排空 |
| `src/formats/wav.c` | 对接文件系统与通用 WAV 解析器 |
| `src/formats/mp3.c` | 分块读取 MP3，调用组件解码器并保留跨 PCM 块的余量 |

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
`/SD:` 与 `/USB:` 都以只读标志常驻挂载，`fs` shell 的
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
audio play /USB:/MUSIC.MP3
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

### USB MSC Device — 电脑写入 TF 卡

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

在串口执行 `usb_msc on`，电脑会看到 TF 卡对应的可移动磁盘。将 WAV 或 MP3 文件复制到
卡中，在电脑上安全弹出后执行 `usb_msc off`。等待 `usb_msc status` 显示
`/SD: mounted, rw`，再用 `fs ls /SD:/` 和 `audio play /SD:/TEST.WAV` 播放。

电脑访问卡时，本地播放器无法打开该卷。共享期间插入或更换 TF 卡时，后台线程
会重新探测介质。执行 `fs` 命令期间会暂缓自动卸载和导出。

## 命令

```text
audio play <path> [loop]               # 异步开始播放，如 audio play /SD:/TEST.WAV
audio play /SD:/MUSIC.MP3 loop         # 循环播放 MP3
audio status                           # 当前文件、last_result 与 app/driver 计数器
audio stop                             # 停止并等待 worker 收尾（最长 3 s）
usb on | off | status                  # 开启、关闭或查询 USB Host
fs ls /                                # 列出已挂载卷（SD:、USB:）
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

- 输入格式与目标格式一致时，WAV 数据或 MP3 解码结果直接写入 Zephyr 环形缓冲
  （8 × 4 KiB）；需要转换时先经 4 KiB 工作缓冲转换。每次读取完成后一起发布
  数据和末块标志。文件读取期间不持有输出锁。
- 预填完成或读到末块时启动 codec，先提交两个 DMA 块。系统工作队列中的
  `tx_done` 回调继续补块。存储供数不及时以静音维持输出，累计欠载次数。
  缓冲已满或等待排空时，播放线程通过条件变量等待 DMA 进展、停止或错误通知。
- `audio play` 提交请求后立即返回。每个文件按自身采样率和声道配置 codec，
  不做重采样。`audio stop` 请求停止并等待清理，超时后可用 `audio status`
  查看是否已回到 `idle`。
- 卷由公共媒体模块常驻挂载，播放只打开/关闭文件并持有卷引用，结束不会卸载
  卷。`/SD:` 默认读写，USB Host 配置下只读；USB MSC 设备模式下
  共享给电脑期间本地卷卸载，停止共享或拔出 USB 后同步并重新挂载。后台线程
  定期校验介质并处理拔卡、U 盘移除/更换后的卸载与重新挂载。
  预读/播放中遇到文件提前 EOF 或声明数据长度超过文件大小按截断
  错误处理。只有非循环播放的合法末块不足 4 KiB 时补零。循环播放 WAV
  或 MP3 时，当前块剩余的空间由下一轮的 PCM 填满。
- 自然结束会等待所有已成功提交的 DMA 块（含预填和静音块）完成；ring 已满或
  自然结束等待 DMA 回调期间若超过 `4 × 块时长 + 1 s` 无进展，按超时失败处理
  并终止输出。`audio status` 的 `app: blocks` 统计成功提交的块数
  （含补静音块），`app: underruns` 是播放途中 ring 补块不及的次数，正常应为
  0；`driver: tx_underrun / tx_err` 在自然播完时会各 +2/+1（尾部 DMA 停止后
  FIFO 欠载标志），属于收尾统计，不是中途断流。
- 播放结束打印 `done`、`stopped` 或 `failed` 及毫秒数、块数和错误计数；
  读取、TX 提交、DMA 回调或停止的首个错误保留到 `last_result`（`done`/`stopped` 为 0，
  失败为负错误码）。失败后可重新执行 `audio play`。

## MP3 播放

- 文件名使用 `.mp3` 后缀，大小写均可。其它文件沿用 RIFF/WAVE 解析路径。
  支持 MPEG-1/2/2.5 Layer III、单声道或双声道、CBR 和 VBR。MP4 容器请用 video 示例。
- Xing/Info 声明了非零音频帧数时，完整帧数不足也会报截断错误。
  没有帧数声明时，只能检测帧或标签本身不完整的情况。
- `prj.conf` 开启 `CONFIG_CPP`、`CONFIG_STD_CPP17` 和 `CONFIG_MP3_DECODER`。
  固定点解码库通过 C 接口使用，播放线程独占 24 KiB 解码状态、4 KiB 输入和
  4608 字节 PCM 暂存，复用 WAV 的输出环形缓冲。读取、解码和输出不分配解码堆内存。
- 按实际采样率和声道启动输出。流中途切换格式会停止播放。循环时从文件头
  重新解析并重置解码历史。`audio status` 的 `bytes` 统计已填入缓冲的有效 PCM
  字节，不含末块补零。MP3 状态显示格式，不按首帧码率估计 VBR 总时长。

## WAV 与 PCM 输出

- 支持单声道和双声道 RIFF/WAVE，含 PCM8、16、24、32 位、IEEE Float32/64
  和 WAVE_FORMAT_EXTENSIBLE。扩展格式的整数有效位按高位对齐。
  声道掩码可省略，指定时仅接受单声道中置或双声道前左、前右。
- 不重采样。内部 codec 支持 8、11.025、12、16、22.05、24、32、44.1、
  48、88.2、96、176.4 和 192 kHz。数据区必须由完整采样帧组成。
- `CONFIG_WAV_PARSER` 提供元数据。`CONFIG_PCM_CONVERT` 负责位深转换，
  `CONFIG_PCM_CONVERT_FLOAT64` 增加双精度浮点输入。转换使用 4 KiB 工作缓冲，
  降低整数位深时舍入并饱和。MP3 的原生输出仍为 PCM16，目标位宽不同时由转换层扩展。
- 与 video 共用 `common/audio/Kconfig`。默认 `CONFIG_PLAYER_PCM_S16`
  直接适配内部 codec。`CONFIG_PLAYER_PCM_S24` 使用 32 位字的高 24 位，
  `CONFIG_PLAYER_PCM_S32` 使用完整 32 位字。后两项需要支持该格式及写入回调的输出设备，
  当前内部 codec 拒绝不支持的宽度。选择输出位宽不会自动启用外置 I²S。
- `audio status` 显示输入容器、有效位数、输出位宽和是否转换。
  `bytes` 统计有效输出字节。输出块恒为 4096 字节，双声道 16 位时有
  1024 帧，双声道 24/32 位时有 512 帧。
