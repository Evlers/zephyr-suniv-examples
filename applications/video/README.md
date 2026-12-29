# video — MP4 命令行播放器

通过 Zephyr Video M2M 硬件解码 H.264，用 AAC-LC 音频同步画面。
Reel 和 R3 支持音视频播放，Nano 默认只播放画面。
单独验证 JPEG、MJPEG 或 H.264 解码时，使用 [VE 驱动示例](../../drivers/video/README.md)。

## 代码结构

```text
applications/video/
├── decoder.dtsi           # 声明 VE 的 Video M2M 设备
├── boards/                # 面板、音频和 USB 的板级配置
└── src/
    ├── main.c             # 初始化与启动提示
    ├── shell.c            # 解析 video 命令并显示状态
    ├── player.c           # 播放、暂停、定位和音画同步
    ├── audio/
    │   ├── audio.c        # 音频启停和状态统计
    │   ├── audio_stream.c # 读取 AAC，解码到 PCM 环形缓冲
    │   └── audio_output.c # 通过 DMA 输出 PCM，维护音频时钟
    └── video/
        ├── decoder.c      # 读取 AVC 样本并提交给 M2M 解码器
        ├── picture.h      # 定义解码画面和显示期间的引用
        ├── presenter.c    # 提交画面并等待显示完成
        └── display.c      # 适配面板，选择直显或写回
```

看音画同步可从 [player.c](src/player.c) 对照 [音频时钟](src/audio/audio_output.c)
和[画面提交](src/video/presenter.c)。时间换算、音轨裁剪和补静音见 `zephyr-components` 中的 `<zephyr/media/container/mp4_timeline.h>`。
MP4 读取见 [common/video](../../common/video)，
卷挂载和 USB 切换见 [common/media](../../common/media)。

## 构建与存储

在工作区根目录选择一种构建方式。USB Host 和 USB MSC 设备模式互斥。

### TF 卡

默认从 `/SD:` 读取 FAT16/FAT32 文件。以下以 Nano 为例。

```sh
west build -p always -b lichee_nano/f1c100s -d build/video-app-nano \
    zephyr-suniv-examples/applications/video
```

带卡槽的 Reel 和 R3 分别用 `evlers_reel/f1c100s` 和 `mangopi_r3/f1c200s`。
为每块板指定独立的 `build/video-app-<目标>` 目录。

### U 盘

```sh
west build -p always -b evlers_reel/f1c100s -d build/video-app-reel-usb \
    zephyr-suniv-examples/applications/video -- \
    -DEXTRA_CONF_FILE=usb_host.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/evlers_reel_usb_host.overlay
```

Reel 使用电池供电和独立 CH343 串口。**先拔掉连接电脑的 Type-C 数据线，再执行 `usb on`**。
接入 OTG 转接头和 U 盘，用 `usb status` 确认 `/USB:` 已挂载。
接回电脑前先停止播放，执行 `usb off` 并确认 `otg=off`。若返回 `-EBUSY`，先结束正在访问 U 盘的操作。

R3 换用 `mangopi_r3/f1c200s` 和 `boards/mangopi_r3_usb_host.overlay`。
Host 自动启动，经 J3 或独立 5 V 供电，U 盘接 J2。`usb off` 不会切断 J2 供电。

Host 模式下 `/SD:` 和 `/USB:` 均只读。U 盘支持 512 字节逻辑扇区的 FAT16、FAT32 和 exFAT。

### 通过 USB MSC 向 TF 卡复制文件

```sh
# MangoPi R3
west build -p always -b mangopi_r3/f1c200s -d build/video-app-r3-usbmsc \
    zephyr-suniv-examples/applications/video -- \
    -DEXTRA_CONF_FILE=usb_msc.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/mangopi_r3_usb_device.overlay

# Evlers Reel：板型换为 evlers_reel/f1c100s，overlay 换为
# boards/evlers_reel_usb_device.overlay。
```

执行 `usb_msc on` 后由电脑独占 TF 卡，本地无法播放。复制完成后先在电脑上安全弹出，
再执行 `usb_msc off`。用 `usb_msc status` 确认 `/SD:` 已重新挂载。

## 播放

```text
video play /SD:/clip.mp4
video status
video pause
video seek 2000
video resume
video stop
```

- U 盘用 `video play /USB:/clip.mp4`。从指定时间开始可用 `video play /SD:/clip.mp4 2000`。
  起点和 `seek` 均以毫秒计，从目标时间或之前最近的同步帧开始，暂停时定位在恢复后生效。
- `video play` 异步启动。换片前等待 `video status` 显示 `idle`。自然结束为 `result=0`，
  主动停止通常为 `-ECANCELED`。画面先结束时会保持最后一帧，直到音频播完。
- `late_dropped` 表示画面落后而跳过的帧，`underruns` 表示音频供数不足。
  `av_sync` 比较 VSYNC 与音频 DMA 时钟，未计入面板和扬声器的物理延迟。
  调节音量见[音频示例](../audio/README.md#播放与音量)。

## 片源要求

- 使用未加密、非分片 MP4，播放第一条 `avc1` 和第一条 AAC-LC 音轨。只支持简单单段编辑列表。
  播放器忽略旋转元数据，需要旋转时请先转码。
- H.264 须为逐行、8 位、4:2:0，宽高均为偶数，最大 1920×1088。只接受一组 SPS/PPS，
  NAL 长度字段为 1、2 或 4 字节。详见[驱动支持范围](https://github.com/Evlers/zephyr-suniv/blob/main/doc/video/README.zh-CN.md)。
- AAC-LC 支持单声道或双声道，每帧 1024 个采样点，不重采样。可用采样率为
  8、11.025、12、16、22.05、24、32、44.1、48、88.2、96 kHz。单个访问单元最大 8 KiB。

### Reel 竖屏转码

使用带 libx264 的 FFmpeg 等比缩放并补黑边。低帧率片源可去掉 `,fps=60`，避免重复帧。

```sh
ffmpeg -n -i input.mp4 -map 0:v:0 -map 0:a:0? \
    -vf "scale=480:800:force_original_aspect_ratio=decrease:force_divisible_by=2,pad=480:800:(ow-iw)/2:(oh-ih)/2,setsar=1,fps=60" \
    -c:v libx264 -preset veryfast -profile:v main -level:v 3.2 -pix_fmt yuv420p -crf 26 \
    -c:a aac -ar 48000 -ac 2 -b:a 128k \
    -x264-params "bframes=1:b-pyramid=none:b-adapt=0:ref=1:aud=1:keyint=60:scenecut=0:slices=50:sliced-threads=0:weightp=0:weightb=0" \
    -movflags +faststart reel.mp4
```

`slices=50` 对应 800 行画面。其它尺寸和色度兼容参数见
[VE 片源制作说明](../../drivers/video/README.md#h264-视频封装为-mp4)。

## 配置与内存

- 保持 `CONFIG_VIDEO_SHELL=n`，避免 Zephyr 与应用注册同名 `video` 命令。
- `CONFIG_VIDEO_PLAYER_LATE_MS` 默认 50 ms，设为 0 可关闭追帧。
- `CONFIG_VIDEO_MP4_SAMPLE_KIB` 默认 256。单个压缩样本和展开后的数据都须在此范围内。
- `CONFIG_VIDEO_SUNIV_M2M_ARENA_MIB` 默认 17 MiB，适用于 1080p、DPB 保留两帧的片源。
  保留四帧时至少需要 25 MiB。其他分辨率见 [M2M 缓冲预算](https://github.com/Evlers/zephyr-suniv/blob/main/doc/video/README.zh-CN.md#m2m-缓冲预算)。
- `CONFIG_VIDEO_SUNIV_M2M_SURFACES` 必须为 2，`CONFIG_VIDEO_BUFFER_POOL_NUM_MAX` 至少为 3。
- `CONFIG_VIDEO_PLAYER_WRITEBACK=y` 为写回预留两块面板大小的 XRGB 缓冲，
  480×272 约 1 MiB，480×800 约 2.93 MiB。关闭后固定直显。
- 默认 `CONFIG_PLAYER_PCM_S16` 适配内部 codec。S24/S32 需要支持相应位宽和 DMA 回调的设备。
  音频缓冲之外，AAC 解码器约占 38.2 KiB，音频解封装工作区占 24 KiB，线程栈占 8 KiB。

### 音频缓冲

PCM 环形缓冲固定为 64 KiB，每块包含 1024 个采样帧。S16 每个声道的样本占 2 字节，
S24 和 S32 均占 4 字节。S24 的有效数据放在 32 位字的高 24 位。

| PCM 输出 | 单声道每块 | 单声道预填 | 双声道每块 | 双声道预填 | 读写缓冲合计 |
|---|---:|---:|---:|---:|---:|
| S16（默认） | 2 KiB | 32 块 | 4 KiB | 16 块 | 24 KiB |
| S24 / S32 | 4 KiB | 16 块 | 8 KiB | 8 块 | 40 KiB |

读写缓冲合计不含环形缓冲。AAC 输入缓冲 `read_buf` 固定为 8 KiB。
解码输出 `pcm_buf`、待发数据 `pending_buf`、静音数据 `silence_block` 和
发送缓冲 `tx_block` 各按一个双声道块分配，播放单声道时也保留相同容量。
