# audio

Evlers Reel 独立音频示例，不依赖 LVGL 或显示驱动：

- `music`：内置循环旋律，48 kHz / 16-bit / 双声道，DAC NDMA 播放；
- `loopback`：麦克风 16 kHz / 16-bit / 单声道 ADC NDMA 采集，经软件环形缓冲
  由 DAC NDMA 播放到扬声器。

## 构建

```sh
west build -p always -b evlers_reel/f1c100s \
    -d zephyr-suniv-examples/build/evlers-reel-audio \
    zephyr-suniv-examples/applications/audio
```

## 命令

```text
audio_app music 5000
audio_app loopback 5000
audio_app stats
codec set_prop codec@1c23c00 volume all 50
codec set_prop codec@1c23c00 mute all 1
codec set_prop codec@1c23c00 mute all 0
```

## 说明

- `music` 和 `loopback` 会在 shell 线程中阻塞到指定时长，结束后自动停止
  DMA 和功放；播放期间不能从同一 shell 再输入命令，先设置音量再播放。
- `volume` 范围 0..100，映射到 `DAC_MIXER_CTRL[5:0]` 的 0..63；上电默认
  50%。
- 功放 NS4150B 使用 PE12/PA_EN，高有效；驱动在启停时处理延时和静音。
- `loopback` 需要麦克风输入；`stats` 打印 TX/RX、underrun/overrun、错误
  计数和录音峰值。
