# audio

Evlers Reel（Allwinner F1C100S）独立音频 application 验收示例，不依赖 LVGL 或
显示驱动。两种模式分别覆盖单向下行 DMA 和双向录放 DMA：

- `music`：内置循环旋律，48 kHz / 16-bit / 双声道，DAC NDMA 播放；
- `loopback`：麦克风 16 kHz / 16-bit / 单声道 ADC NDMA 采集，经软件环形缓冲
  由 DAC NDMA 播放到扬声器；录放同时运行；
- `stats`：打印应用和驱动的 TX/RX 块数、underrun/overrun、错误计数、录音峰值和非零样本数。

## 硬件

- codec 基址 `0x01c23c00`，IRQ 21；
- DAC/ADC DMA DRQ `0x0c`；播放 NDMA 通道 2，录音 NDMA 通道 3；
- 麦克风：ZTS6216 模拟麦 -> MICIN，内部 MIC boost/ADC；
- 功放：NS4150B，PE12/PA_EN，高有效；默认开启延迟 10 ms、关闭延迟 20 ms；
- 采样：music 48 kHz 双声道；loopback 16 kHz 单声道，块大小 1024 B。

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
```

`music` 和 `loopback` 会在 shell 线程中阻塞到指定时长，结束后自动停止 DMA
和功放并打印统计。

## 音量与静音

`prj.conf` 已启用 `CONFIG_AUDIO_CODEC_SHELL=y`。设备名以 `device list` 为准，
本板是 `codec@1c23c00`：

```text
codec set_prop codec@1c23c00 volume all 50   # 0..100
codec set_prop codec@1c23c00 mute all 1      # 静音
codec set_prop codec@1c23c00 mute all 0      # 取消静音
```

`volume` 映射到 `DAC_MIXER_CTRL[5:0]`，0/50/100 分别对应 0/31/63；上电默认
应用 50%。`music`/`loopback` 在 shell 线程中阻塞，播放期间不能从同一 shell
再输入命令，先设置音量再播放。麦克风输入增益（0..7）驱动支持
`AUDIO_PROPERTY_INPUT_VOLUME`，但上游 `codec` shell 没有暴露该属性。

## 验收

1. `music` 播放内置旋律，扬声器音量/音调正常；`app_tx` 随播放时间增加，
   `tx_drops` 为 0，驱动 `tx_underruns`/`tx_overruns` 为 0；
2. `loopback` 对麦克风说话，扬声器实时回放；`rx_blocks`、`rx_peak` 随声音
   变化，`loop_underruns`/`loop_overruns` 为 0；
3. 录放同时运行时无相互丢块，停止后功放先静音、延时关闭，无 pop；
4. 反复执行 music/loopback，start/stop 可恢复，无 DMA 残留；
5. 记录串口统计、示波器波形（DAC/ADC、PA_EN 时序）和实际听感。

## 实测（2026-12-04，Evlers Reel，FEL RAM）

实测镜像：
105,024 B，SHA-256
`087a0df3b79669795f223340b082529dbf3b8deca9bc286213b47d682ba388e7`。

驱动统计是同一镜像内的累计值；应用的 `app_tx`、`rx_blocks`、峰值和非零样本
计数在每条命令开始时清零。以下运行使用默认 50% 输出音量。

| 命令 | 结果 |
| --- | --- |
| `audio_app stats`（基线） | 所有计数为 0，`busy=0` |
| `audio_app music 5000` | `app_tx=236`，驱动 `tx` 增量 234；`tx_underrun=0`、`tx_overrun=0`、`tx_err=0`、`app_tx_drops=0` |
| `audio_app loopback 10000` | `rx_blocks=314`，`rx_peak=715`，`rx_nonzero=160601/160768`；驱动 `tx` 增量 312、`rx=314`；所有 underrun/overrun/error 为 0 |
| 3 轮 `music 1500` + `loopback 1500` | 每轮 `music` 的 `app_tx=72`；每轮 `loopback` 的 `rx_blocks=49`、`rx_peak` 为 617/772/835、`rx_nonzero` 为 25056/25064/25067（每轮 25088 样本）；`busy=0`、`app_tx_drops=0`，所有驱动错误计数为 0 |

音量寄存器验证（`devmem 0x01c23c20 32`）：

| 操作 | DAC_MIXER_CTRL | 低 6 位 |
| --- | --- | --- |
| 上电默认 | `0xfce3031f` | 31（50%） |
| `volume all 0` | `0xfce30300` | 0 |
| `volume all 50` | `0xfce3031f` | 31 |
| `volume all 100` | `0xfce3033f` | 63 |
| `mute all 1` | `0xf0e3033f` | 清除左右 unmute 位 |
| `mute all 0` | `0xfce3033f` | 恢复 unmute 位 |

`loopback` 采集到明显非零峰值和非零样本，说明 ADC 实际收到了信号，不是零填充
的 FIFO。现场试听确认：30% 能听见但声压很低、底噪明显；50% 以上可以正常听。
`music` 测试音只有约 -13.4 dBFS，DAC 数字音量又是 12（约 -14 dB），低音量下
噪声占主导，当前判断是测试信号幅度/增益分配，不是 DMA 或 codec 故障。全幅
WAV/100% 对照、音调、失真、pop 和功放开关时序仍待确认。本轮只通过 FEL
加载到 RAM，未写 NOR 或产品存储。

## 实测（2026-12-03，Evlers Reel，FEL RAM）

| 命令 | 结果 |
| --- | --- |
| `music 5000` | app_tx=236，driver tx=234；tx_underrun=0，tx_overrun=0，tx_err=0 |
| `loopback 5000` | rx_blocks=158；rx_peak=666，rx_nonzero=80801/80896；rx_overrun=0，rx_err=0，loop_underruns=0，loop_overruns=0 |
| 3 轮 `music 1500` + `loopback 1500` | 每轮 rx_peak/rx_nonzero 分别 724/25063、890/25060、610/25045（每轮 25088 样本）；累计 tx=741，rx=305，所有 underrun/overrun/error 为 0 |

`loopback` 首次实测 `rx_peak=0`。根因是 ADC FIFO 的 `RX_FIFO_MODE`
（`ADC_FIFOC` bit24）未置位：16-bit 样本落在 RXDATA[31:16]，16-bit NDMA
读到的是低半字零。置位后实测：

| 状态 | ADC_FIFOC | ADC_MIXER_CTRL | ADC_CNT | peak / nonzero |
| --- | --- | --- | --- | --- |
| 修复前（停止后） | `0x60010f82`（mode 位为 0） | `0x0004200b`（ADC_EN 已关） | — | 0 / 0 |
| 修复后（录放中） | `0x71010f92` | `0x8004200b` | `0x0000047a` 起 | 552 / 49094（3 s） |

参考 BSP 的 `drv_audio.c` 对 16-bit 录音同样置 `RX_FIFO_MODE`，其源码
寄存器值应为 `ADC_FIFOC=0x71010f90`、`ADC_MIXER_CTRL=0x8004200b`（Zephyr
仅多置了 ADC overrun IRQ 使能 bit1）。本次只验证了环境底噪，没有使用已知
声源做静音/有声段对照；麦克风实际拾音、扬声器听感、pop 和功放静音时序
留待现场试听。

## 状态

- 驱动、板级 DTS、独立 application 已完成；
- 2026-12-04 复测：播放、录放双向 DMA、ADC peak/nonzero、3 轮重复启停全部通过，
  所有 underrun/overrun/error 为 0；以上为 Evlers Reel 实测结果；
- `codec` shell 的输出音量/静音已验证，`volume 0/50/100` 对应
  `DAC_MIXER_CTRL[5:0]=0/31/63`；上电默认 50%。
