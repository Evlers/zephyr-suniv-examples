# audio — 音频文件播放

用 `audio play` 播放 TF 卡或 U 盘中的文件。仅需试音或麦克风回环时，使用
[音频驱动示例](../../drivers/audio/README.md)。

## 支持的音频格式

播放器按文件头和音轨信息识别格式。扩展名相同的文件可能使用不同编码，改名不会转换格式。
下表按示例默认配置列出，播放限单声道或双声道。

| 文件扩展名 | 容器或封装 | 音频编码 | 当前支持 |
| --- | --- | --- | --- |
| `.wav` | RIFF/WAVE | 整数 PCM、IEEE 浮点 PCM | 支持，整数 8/16/24/32 位，浮点 32/64 位 |
| `.wav` | RIFF/WAVE | ADPCM、A-law、μ-law | 不支持 |
| `.mp3` | MPEG 音频帧流 | MPEG-1/2/2.5 Layer III | 支持 CBR 和 VBR |
| `.aac` | ADTS | AAC-LC | 支持，每帧一个原始数据块 |
| `.m4a`、`.mp4` | MPEG-4 | AAC-LC | 支持，播放第一条 AAC 音轨 |
| `.aac`、`.m4a` | ADTS、MPEG-4 | HE-AAC | 不支持 |
| `.m4a` | MPEG-4 | ALAC | 不支持 |
| `.flac` | 原生 FLAC | FLAC | 支持 |
| `.ogg`、`.oga` | Ogg | Vorbis | 支持，保留原采样率 |
| `.opus`、`.ogg`、`.oga` | Ogg | Opus | 支持，解码输出 48 kHz |
| `.ogg`、`.oga` | Ogg | FLAC、Speex | 不支持 |
| `.webm`、`.mka` | WebM、Matroska | Opus、Vorbis | 不支持 |
| `.wma` | ASF | WMA | 不支持 |
| `.ape` | Monkey’s Audio | APE | 不支持 |
| `.aif`、`.aiff` | AIFF | PCM | 不支持 |

例如，`.m4a` 需要确认音轨是 AAC-LC 还是 ALAC，`.ogg` 则要看首包标识。
需要同时播放 MP4 画面和声音时，使用 [video](../video/README.md)。

## 代码结构

```text
src/
├── main.c             # 初始化存储，检查音频设备
├── shell.c            # 解析 audio 命令
├── player.c           # 处理播放和停止请求，汇总播放结果
├── input.c            # 识别文件头，按偏移读取数据
├── source.c           # 打开文件，选择格式，按块读取和循环
├── formats/
│   ├── wav.c          # 解析 WAV，读取采样数据
│   ├── flac.c         # 分块读取无损 PCM，保留源位宽
│   ├── ogg.c          # 识别 Vorbis 和 Opus，处理链式文件与循环
│   ├── mp3.c          # 分块解码 MP3，保留跨块的 PCM 数据
│   ├── adts.c         # 校验 ADTS 帧头并读取 AAC 数据
│   ├── m4a.c          # 分页读取 MP4 音轨，按编辑列表裁剪
│   └── aac.c          # 共用 AAC-LC 解码器，衔接 PCM 块
└── pcm_output.c       # 管理 PCM 缓冲、DMA 回调和播放结束时的排空
```

从 [player.c](src/player.c) 跟读一次播放请求。[pcm_output.c](src/pcm_output.c)
通过回调向 [source.c](src/source.c) 取数，新增格式时可复用输出逻辑。
卷挂载和 USB 切换见 [common/media](../../common/media)。

## 构建与接线

在工作区根目录按存储方式选择一个配置。USB Host 和 USB MSC 设备模式互斥。

### MangoPi R3 — TF 卡

```sh
west build -p always -b mangopi_r3/f1c200s \
    -d build/mangopi-r3-audio \
    zephyr-suniv-examples/applications/audio
```

TF 卡自动挂载到 `/SD:`，默认可读写，不自动格式化。
R3 的 OUT−、OUT+、HPCOM 分别接到 P1 的 16–18 脚。

### Evlers Reel — U 盘

```sh
west build -p always -b evlers_reel/f1c100s \
    -d build/evlers-reel-audio \
    zephyr-suniv-examples/applications/audio -- \
    -DEXTRA_CONF_FILE=usb_host.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/evlers_reel_usb_host.overlay
```

Reel 使用电池供电和独立 CH343 串口。**先拔掉连接电脑的 Type-C 数据线，再执行 `usb on`**。
接入 OTG 转接头和 U 盘，用 `usb status` 确认 `/USB:` 已挂载。
接回电脑前先停止播放，执行 `usb off` 并确认 `otg=off`。若返回 `-EBUSY`，先结束正在访问 U 盘的操作。

Host 模式下 `/SD:` 和 `/USB:` 均只读。U 盘支持 512 字节逻辑扇区的 FAT16、FAT32 和 exFAT。

### 通过 USB MSC 向 TF 卡复制文件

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

执行 `usb_msc on` 后由电脑独占 TF 卡，本地无法播放。复制完成后先在电脑上安全弹出，
再执行 `usb_msc off`。用 `usb_msc status` 确认 `/SD:` 已重新挂载。

## 播放与音量

```text
fs ls /SD:/
audio play /SD:/TEST.WAV
audio status
audio stop
audio play /SD:/MUSIC.MP3 loop
```

M4A 用 `audio play /SD:/VOICE.M4A`，ADTS 流用 `audio play /SD:/STREAM.AAC loop`。
U 盘用 `audio play /USB:/MUSIC.MP3`。播放异步启动，换歌前先停止并等待 `audio status` 显示 `idle`。
播放中可调节音量（0–100，默认 50），用 `device list` 确认设备名。

```text
codec set_prop codec@1c23c00 volume all 30
codec set_prop codec@1c23c00 mute all 1
codec set_prop codec@1c23c00 mute all 0
```

## 格式与排错

WAV 始终启用，其余格式可在 Kconfig 中分别关闭。

- Ogg 按首包识别 Vorbis（`CONFIG_AUDIO_PLAYER_VORBIS`）和 Opus（`CONFIG_AUDIO_PLAYER_OPUS`）。
  用 `audio play /SD:/VOICE.OPUS` 或 `audio play /USB:/MUSIC.OGG loop` 播放。
  链式文件各段的输出采样率和声道数须一致。
  启用 Opus 时播放线程默认预留 64 KiB 栈，长包解码需要更多栈空间，调小
  `CONFIG_AUDIO_PLAYER_STACK_SIZE` 前请用最长包实测。
- FLAC（`CONFIG_FLAC_DECODER`）使用 `audio play /SD:/MUSIC.FLAC`。
  保留源位宽到 PCM 转换阶段，内部 codec 仍输出 16 位。默认在完整播放后核对文件提供的
  MD5，关闭 `CONFIG_AUDIO_PLAYER_FLAC_MD5` 仍会检查帧 CRC。高采样率播放出现欠载时，
  可增大 `CONFIG_AUDIO_PLAYER_PCM_BLOCKS`，每块 4 KiB，启动前会先填充缓冲。
- MP3（`CONFIG_MP3_DECODER`）支持跳过开头的 ID3v2 标签。
- AAC（`CONFIG_AUDIO_PLAYER_ADTS`）跳过 ID3v2 标签和 ADTS 可选的 CRC 字段，不校验 CRC。
  流中切换采样率、声道或出现截断帧会停止播放。
- M4A（`CONFIG_AUDIO_PLAYER_M4A`）要求 MP4 以 `ftyp` 开头，未分片且未加密。
  单个压缩样本最多 8 KiB，支持简单单段编辑列表和前置静音。
- 两种 AAC 输入均要求每帧 1024 个采样点。
  循环时按有效 PCM 拼接。ADTS 缺少裁剪信息，编码时引入的首尾填充会保留。
- WAV 的 `WAVE_FORMAT_EXTENSIBLE` 整数有效位须高位对齐。
  声道掩码可省略，指定时仅接受单声道中置或双声道前左、前右。
- 播放器不重采样。内部 codec 支持 8、11.025、12、16、22.05、
  24、32、44.1、48、88.2、96、176.4 和 192 kHz。
- 默认 `CONFIG_PLAYER_PCM_S16` 适配内部 codec。`CONFIG_PLAYER_PCM_S24`（32 位字的高 24 位）
  和 `CONFIG_PLAYER_PCM_S32` 需要支持相应位宽及写入回调的输出设备，选择位宽不会启用外置 I²S。
- `audio status` 显示输入格式、输出位宽和 `last_result`。`app: underruns` 表示播放中供数不足。
  若自然结束时仅 `driver: tx_underrun` 和 `tx_err` 分别增加 2 和 1，通常是 DMA 停止后的 FIFO 收尾计数。
