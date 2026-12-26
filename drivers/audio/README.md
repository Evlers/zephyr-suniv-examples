# audio — 试音与麦克风回环

Evlers Reel 内部 codec 示例。`music` 循环播放内置旋律（48 kHz 双声道），
`loopback` 把麦克风输入送到扬声器（16 kHz 单声道）。播放文件请用
[音频应用](../../applications/audio/README.md)。

## 构建

```sh
west build -p always -b evlers_reel/f1c100s \
    -d build/evlers-reel-audio-driver \
    zephyr-suniv-examples/drivers/audio
```

## 命令

先调低音量，避免麦克风和扬声器产生啸叫。播放期间当前串口会等待命令结束，时长单位为毫秒。

```text
codec set_prop codec@1c23c00 volume all 30
audio music 5000
audio loopback 5000
audio stats
```

- 音量范围 0–100。`codec set_prop codec@1c23c00 mute all 1` 静音，改为 `0` 恢复。
- `audio stats` 可查看录音峰值、收发和欠载计数。麦克风电平偏低时检查
  `CONFIG_CODEC_SUNIV_ADC_INPUT_GAIN`、`CONFIG_CODEC_SUNIV_MIC_BOOST` 和
  `CONFIG_CODEC_SUNIV_MIC_BOOST_GAIN`。功放使能脚为 PE12，高有效。
