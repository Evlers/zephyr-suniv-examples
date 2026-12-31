# audio — 音频文件播放

用 `aplay` 播放 TF 卡或 U 盘中的文件。仅需试音或麦克风回环时，使用
[音频驱动示例](../../drivers/audio/README.md)。

默认启用 WAV、MP3、ADTS AAC、M4A、FLAC、Ogg Vorbis 和 Ogg Opus，可在
[prj.conf](prj.conf) 中按需裁剪。扩展名相同的文件可能采用不同编码，
具体封装、编码及配置见[播放器支持表](https://github.com/Evlers/zephyr-components/blob/main/libs/media/audio/player/README.zh-CN.md)。
播放 MP4 画面和声音请用 [video](../video/README.md)。

[main.c](src/main.c) 初始化存储、绑定内部 codec 并设置音量。关闭
`CONFIG_AUDIO_PLAYER_SHELL` 后，应用仍可直接调用播放器 C API。

## 构建与接线

在工作区根目录按存储方式选择一个配置。USB Host 和 USB MSC 设备模式互斥。

**拔出介质、关闭 USB Host 或导出 TF 卡前，先执行 `aplay stop`，确认 `aplay status` 显示 `idle`。**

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
接回电脑前执行 `usb off` 并确认 `otg=off`。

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

执行 `usb_msc on` 将 TF 卡交给电脑。复制后在电脑上安全弹出，再执行 `usb_msc off`。
用 `usb_msc status` 确认 `/SD:` 已重新挂载。

## 播放与音量

```text
fs ls /SD:/
aplay /SD:/TEST.WAV
aplay status
aplay stop
aplay /SD:/MUSIC.MP3 loop
```

M4A 用 `aplay /SD:/VOICE.M4A`，ADTS 流用 `aplay /SD:/STREAM.AAC loop`。
U 盘用 `aplay /USB:/MUSIC.MP3`。播放异步启动，换歌前先停止并等待 `aplay status` 显示 `idle`。
用 `aplay volume` 查看播放器设置，`aplay volume 30` 调整音量。Suniv 范围为 0–100，
初始值由 `CONFIG_CODEC_SUNIV_DEFAULT_VOLUME` 决定（默认 50）。
播放中可调，切换曲目后保留。调节音量不会解除静音。

```text
aplay volume
aplay volume 30
codec set_prop codec@1c23c00 mute all 1
codec set_prop codec@1c23c00 mute all 0
```

## 输出限制与排错

Suniv 驱动在最后一块 DMA 完成后负责排空 DAC FIFO。保持 `CONFIG_AUDIO_PLAYER_DRAIN_MS=0`，
避免额外的固定延时。使用支持 `AUDIO_DAI_TYPE_PCM` 的驱动版本。

- 内部 codec 仅输出 16 位单声道或立体声。播放器不重采样，常用采样率包括
  8、11.025、12、16、22.05、24、32、44.1、48、88.2、96、176.4 和 192 kHz。
- `aplay status` 的 `last_result` 在空闲后反映本次播放结果。若 `underruns` 增长，
  检查存储读取速度，或增加 `CONFIG_AUDIO_PLAYER_PCM_BLOCKS`，每块默认 4 KiB。
