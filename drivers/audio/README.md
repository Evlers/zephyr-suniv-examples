# audio

Evlers Reel 内部 audio codec/DMA 驱动测试示例，不依赖 LVGL 或显示驱动：

- `music`：内置循环旋律，48 kHz / 16-bit / 双声道，DAC NDMA 播放；
- `loopback`：麦克风 16 kHz / 16-bit / 单声道 ADC NDMA 采集，经软件环形缓冲
  由 DAC NDMA 播放到扬声器。

## 构建

```sh
west build -p always -b evlers_reel/f1c100s \
    -d build/evlers-reel-audio-driver \
    zephyr-suniv-examples/drivers/audio
```

## 命令

```text
audio music 5000
audio loopback 5000
audio stats
codec set_prop codec@1c23c00 volume all 50
codec set_prop codec@1c23c00 mute all 1
codec set_prop codec@1c23c00 mute all 0
```

## 说明

- `music` 和 `loopback` 会在 shell 线程中阻塞到指定时长，结束后自动停止
  DMA 和功放；播放期间不能从同一 shell 再输入命令，先设置音量再播放。
- `volume` 范围 0..100，映射到 `DAC_MIXER_CTRL[5:0]` 的 0..63；上电默认由
  `CONFIG_CODEC_SUNIV_DEFAULT_VOLUME` 决定（默认 50）。
- DAC 数字衰减由 `CONFIG_CODEC_SUNIV_DAC_DVOL` 配置（0..63，默认 0 即 0 dB，
  63 约 -73 dB）。ADC 输入增益和 MIC boost 由
  `CONFIG_CODEC_SUNIV_ADC_INPUT_GAIN`（默认 4）和
  `CONFIG_CODEC_SUNIV_MIC_BOOST_GAIN`（默认 3）配置，MIC boost 使能由
  `CONFIG_CODEC_SUNIV_MIC_BOOST`（默认 y）控制。
- 功放 NS4150B 使用 PE12/PA_EN，高有效；驱动在启停时处理延时和静音。
- `loopback` 需要麦克风输入；`stats` 打印 TX/RX、underrun/overrun、错误
  计数和录音峰值。
