# audio — WAV 和 MP3 播放

用 `audio play` 播放 TF 卡或 U 盘中的文件。仅需试音或麦克风回环时，使用
[音频驱动示例](../../drivers/audio/README.md)。

## 代码结构

```text
src/
├── main.c             # 初始化存储，检查音频设备
├── shell.c            # 解析 audio 命令
├── player.c           # 处理播放和停止请求，汇总播放结果
├── source.c           # 打开文件，选择格式，按块读取和循环
├── formats/
│   ├── wav.c          # 解析 WAV，读取采样数据
│   └── mp3.c          # 分块解码 MP3，保留跨块的 PCM 数据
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

U 盘用 `audio play /USB:/MUSIC.MP3`。播放异步启动，换歌前先停止并等待 `audio status` 显示 `idle`。
播放中可调节音量（0–100，默认 50），用 `device list` 确认设备名。

```text
codec set_prop codec@1c23c00 volume all 30
codec set_prop codec@1c23c00 mute all 1
codec set_prop codec@1c23c00 mute all 0
```

## 格式与排错

- 以 `.mp3` 结尾的文件按 MPEG-1/2/2.5 Layer III 解码，支持 CBR 和 VBR。
  其余文件按 WAV 解析。MP4 请用 [video](../video/README.md)。
- WAV 支持 PCM 8/16/24/32 位、IEEE Float32/64 和 WAVE_FORMAT_EXTENSIBLE。
  扩展格式的整数有效位须高位对齐。声道掩码可省略，指定时仅接受单声道中置或双声道前左、前右。
- 仅支持单声道、双声道，不重采样。内部 codec 支持 8、11.025、12、16、22.05、
  24、32、44.1、48、88.2、96、176.4 和 192 kHz。
- 默认 `CONFIG_PLAYER_PCM_S16` 适配内部 codec。`CONFIG_PLAYER_PCM_S24`（32 位字的高 24 位）
  和 `CONFIG_PLAYER_PCM_S32` 需要支持相应位宽及写入回调的输出设备，选择位宽不会启用外置 I²S。
- `audio status` 显示输入格式、输出位宽和 `last_result`。`app: underruns` 表示播放中供数不足。
  若自然结束时仅 `driver: tx_underrun` 和 `tx_err` 分别增加 2 和 1，通常是 DMA 停止后的 FIFO 收尾计数。
