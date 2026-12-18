# music

Evlers Reel / MangoPi R3 的独立 WAV 音乐播放示例，不依赖 LVGL 或显示栈。
从 FAT 卷读取 16-bit PCM WAV，经内部 suniv codec DAC 播放：

- `/SD:`：TF/SD 卡（MangoPi R3 等有卡槽的板子）；
- `/USB:`：USB OTG 主机 U 盘（Evlers Reel，需 `usb_host.conf` + overlay）；
- `/DDR:`：可选的 DDR 内存盘，bench 测试用（无卡、无 U 盘时，见下文）。

Zephyr v4.5 没有内建 WAV/MP3 解码库，本示例自带轻量 RIFF/WAVE 头解析
（`src/wav.c`），只接受 16-bit PCM mono/stereo。suniv 内部 codec DAC 硬件
只支持 16-bit 数据，本示例不做 24/32-bit 或 float 到 16-bit 的转换；PCM
数据不经过任何转换直接送 DAC（bit-exact，适合做内部 codec 音质测试）。
MP3 需另接第三方解码器（如 Helix/minimp3），当前不支持。

## 构建

### Evlers Reel — USB OTG U 盘

```sh
west build -p always -b evlers_reel/f1c100s \
    -d build/evlers-reel-music \
    zephyr-suniv-examples/applications/music -- \
    -DEXTRA_CONF_FILE=usb_host.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/evlers_reel_usb_host.overlay
```

`usb_host.conf` 打开 USB host（MUSB 主机控制器 + `USBH_MSC_CLASS` +
`USBH_MSC_DISK`）和 BQ24259 OTG 升压，FAT 卷挂载点 `/USB:`（只读挂载，
播完/失败后卸载，换盘可重新执行命令）；自定义卷表为 `SD,USB`，保留
`prj.conf` 的 `/SD:`。必须电池供电且 Type-C 口不能有
外部 VBUS；U 盘走 Type-C OTG 转接头，串口走独立的 CH343。支持 512 B
扇区的 FAT16/FAT32/exFAT。

### MangoPi R3 — TF 卡

```sh
west build -p always -b mangopi_r3/f1c200s \
    -d build/mangopi-r3-music \
    zephyr-suniv-examples/applications/music
```

基础 `prj.conf` 启用 FATFS + SDHC/SDMMC 磁盘；每个播放/列表任务开始时挂载
`/SD:`、结束后卸载（`FS_MOUNT_FLAG_NO_FORMAT`，不格式化卡），挂载失败会回滚
本次 FatFs 注册和磁盘引用。`boards/mangopi_r3_f1c200s.overlay`
打开内部 codec 节点（SoC dtsi 里默认 disabled）：MangoPi R3 的模拟输出
OUT-/OUT+/HPCOM 在 P1 排针 16–18 脚，板载 PAM8403 功放不需要使能脚，因此
overlay 不设 `amp-gpios`。

## 命令

```text
music list /SD: | /USB: | /DDR:        # 异步列出卷上的文件
music play <path> [loop]               # 异步开始播放，如 music play /SD:/TEST.WAV
music status                           # 当前文件、last_result 与 app/driver 计数器
music stop                             # 停止并等待 worker 收尾（最长 3 s）
```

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

- 音量范围为 `0..100`，驱动上电默认 `50`；修改立即生效，`music play` 不会
  重置已设置的音量或静音状态。
- 重启/复位后恢复驱动默认音量 `50`。
- `codec` shell 在 codec 启动后也可调整，无需停止播放。

## 说明

- 存储 IO 与 DMA 消费通过 8×4 KB 环形缓冲解耦；worker 线程负责挂载/解析
  WAV、列目录并持续补给 ring，codec `tx_done` 回调（系统工作队列，非 ISR）
  取块调用 `audio_codec_write()`，空档补静音并计 underrun。
- 开播前先预填 ring，再配置并启动 codec、提交首两块启动 DMA，避免开头
  underrun；`music play` 和 `music list` 都在 worker 线程异步执行并立即返回，
  播放/列目录中 `music stop` / `music status` 仍可用，`music stop` 可取消列表；
  每个文件按自身采样率/声道重新配置 codec，不做重采样。
- 每次任务开始挂载、结束释放对应卷；挂载失败回滚本次 FatFs 注册和磁盘引用，
  打开失败、读错、正常结束和主动停止都会先关闭文件再卸载，卸载失败在下次
  任务前重试。预读/播放中遇到文件提前 EOF 或声明数据长度超过文件大小按截断
  错误处理，不会补零当作正常结束；只有合法末块不足 4 KiB 时补零。
- 自然结束会等待所有已成功提交的 DMA 块（含预填和静音块）完成；ring 已满或
  自然结束等待 DMA 回调期间若超过 `4 × 块时长 + 1 s` 无进展，按超时失败处理
  并终止输出。`music status` 的 `app: blocks` 统计成功提交的块数
  （含补静音块），`app: underruns` 是播放途中 ring 补块不及的次数，正常应为
  0；`driver: tx_underrun / tx_err` 在自然播完时会各 +2/+1（尾部 DMA 停止后
  FIFO 欠载标志），属于收尾统计，不是中途断流。
- 播放结束打印 `done`、`stopped` 或 `failed` 及毫秒数、块数和错误计数；
  读取、TX 提交或停止的首个错误保留到 `last_result`（`done`/`stopped` 为 0，
  失败为负错误码）。失败后可重新执行 `music play`。

## 支持的 WAV 格式

本示例不是通用 WAV 播放器，只支持 **16-bit PCM** WAV（suniv 内部 codec DAC
硬件只接受 16-bit 数据）。24-bit、32-bit PCM、32-bit float 以及压缩 WAV 均不支持，
`music play` 会返回 `-ENOTSUP`（错误码 `-134`），请先转换为 16-bit PCM：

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
`MUSIC_DDR_FAT_DIR` 指定 WAV 目录，每次构建自动重新生成），启动时拷到 DDR
`0x81000000`（`boards/ddr_fat.overlay` 的 `memory@81000000` 节点），然后
像普通卷一样挂载为 `/DDR:`：

```sh
west build -p always -b evlers_reel/f1c100s \
    -d build/evlers-reel-music-ddr \
    zephyr-suniv-examples/applications/music -- \
    -DEXTRA_CONF_FILE=ddr_fat.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/ddr_fat.overlay \
    -DMUSIC_DDR_FAT_DIR=$PWD/build/music-ddr-wavs
```

- 0x81000000 起 8 MiB 在 32 MiB（F1C100s）和 64 MiB（F1C200s）上都在 Zephyr
  镜像之后，不要和占用该地址的功能同时使用；
- `ddr_fat.conf` 的自定义挂载点列表为 `"SD,DDR"`（保留 `/SD:`）；
- 镜像大小由 `-DMUSIC_DDR_FAT_SIZE_MB` 调整（默认 8），ramdisk 的
  `sector-count` 需同步改 overlay（512 × 16384 = 8 MiB）；
- 换素材后需重新构建镜像并重新装载固件。
