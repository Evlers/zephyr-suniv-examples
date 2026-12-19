# MP4 视频播放器

`video_player` 从文件读取 MP4，用 minimp4 分页读取索引，通过 Zephyr Video M2M
队列送入 AVC 硬件解码器，按视频 PTS 在面板上播放。选择第一条 AVC 轨道，
忽略音频。支持普通 MP4 的 `avc1`、逐行 8 位 4:2:0、单组 SPS/PPS，以及
1、2、4 字节 NAL 长度字段。分片 MP4、HEVC、音频同步和图形界面不在本示例范围内。

## 目录

```text
applications/video_player/
├── CMakeLists.txt
├── Kconfig
├── prj.conf                  # 默认：FAT/SD + Video M2M，17 MiB AVC 池
├── usb_host.conf             # 可选：USB Host 文件播放
├── decoder.dtsi              # ve_video 设备 overlay
├── boards/                   # 板级 overlay/conf
└── src/
    ├── main.c                # `player` 命令与启动
    ├── player.c/.h           # 播放、定位、停止与 PTS 时钟
    ├── decoder.c             # 样本读取/NAL 展开与 Video M2M 解码
    ├── presenter.c           # 写回/显示任务的异步提交与确认
    └── display.c             # 面板适配与 direct/wb 显示
```

公共的 MP4 读取、文件缓冲和 USB 辅助代码位于 [common/video](../../common/video)。

## 构建

默认从 FAT16/FAT32 的 TF 卡读取，需要 MP4 解封装库和 Suniv Video M2M 驱动。
Nano 使用 480×272 RGB666 面板，R3 使用 480×272 RGB565 面板，Reel 使用板载面板。

```sh
west build -p always -b lichee_nano/f1c100s -d build/player-nano \
    zephyr-suniv-examples/applications/video_player
```

切换到带卡槽的 Reel 或 R3 时将板型换为 `evlers_reel/f1c100s` 或
`mangopi_r3/f1c200s`，分别使用独立构建目录。

Reel 使用 U 盘时，选择 USB Host 配置。通过电池供电，让板上 OTG 升压电路
为 U 盘提供 VBUS。不要同时在 Type-C 口接外部 VBUS。使用独立串口控制。

```sh
west build -p always -b evlers_reel/f1c100s -d build/player-reel-usb \
    zephyr-suniv-examples/applications/video_player -- \
    -DEXTRA_CONF_FILE=usb_host.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/evlers_reel_usb_host.overlay
```

R3 的 USB Host 配置使用 `boards/mangopi_r3_usb_host.overlay`，需为板子和
U 盘提供合适的 5 V 电源。U 盘支持 FAT16/FAT32/exFAT，逻辑扇区 512 字节。
文件只读打开，播放结束后卸载。切换 USB 角色需要重新构建。

## Reel 竖屏片源

以下命令使用带 libx264 的 FFmpeg，将方形像素的逐行视频等比缩放到
480×800 并居中补黑边。使用原生 60 fps 素材评估运动流畅度。
低帧率片源经 `fps=60` 补帧后会出现重复画面。实际显示帧率受面板刷新率、
解码耗时和存储带宽限制。

```sh
ffmpeg -n -i input.mp4 -map 0:v:0 -an \
    -vf "scale=480:800:force_original_aspect_ratio=decrease:force_divisible_by=2,pad=480:800:(ow-iw)/2:(oh-ih)/2,setsar=1,fps=60" \
    -c:v libx264 -preset veryfast -profile:v main -level:v 3.2 -pix_fmt yuv420p -crf 26 \
    -x264-params "bframes=1:b-pyramid=none:b-adapt=0:ref=1:aud=1:keyint=60:scenecut=0:slices=50:sliced-threads=0:weightp=0:weightb=0" \
    -movflags +faststart reel.mp4
```

`slices=50` 对应 800 行画面中的 50 个宏块行；调整高度时按
`ceil(高度 / 16)` 重新计算。横屏旋转方法和色度兼容说明见
[驱动示例的片源制作说明](../../drivers/video/README.md)。

## 用法

```text
player play /SD:/clip.mp4
player status
player pause
player seek 2000
player resume
player stop
player play /SD:/clip.mp4 2000
```

- `play` 异步启动。可选位置和 `seek` 的单位均为毫秒。定位到不晚于请求时间的
  同步样本，从那里重新播放。暂停时请求定位，恢复后生效。播放中再次启动返回
  `-EBUSY`。停止后等 `status` 显示 `idle` 再打开文件。
- USB Host 构建可用 `player usb` 查询设备，`player play /USB:/clip.mp4` 播放。
- `status` 显示状态、返回值、已显示帧数、总样本数、定位起点 `first`、尺寸、
  显示路径和统计。正常播完为 `state=idle result=0`，主动停止通常返回
  `-ECANCELED`。`position_ms` 使用轨道原始 PTS，未套用 MP4 编辑列表。
  `discarded` 累计 IDR 处被丢弃的待显示帧。未定位且正常播完时
  `frames + discarded` 应等于 `samples`。`frames`、`fps`、`max_interval_us`、
  `fence_us` 和各阶段平均耗时用于分析播放与显示性能；各统计不可直接相加
  估算帧率。
- 只改容器不能消除色度预测偏差；对梯度较大的受控素材，建议按宏块行切片，
  参见[驱动示例的片源制作说明](../../drivers/video/README.md)。

## 配置与内存

- `CONFIG_VIDEO_SUNIV_M2M_ARENA_MIB` 默认 17 MiB，适用于 1080p、`D=2` 配置；
  `D=4` 至少 25 MiB，实际容量以 `suniv_ve_h264_probe()` 返回的
  `workspace_bytes` 为准。
- `CONFIG_VIDEO_SUNIV_M2M_SURFACES=2` 为播放器提供双缓冲；
  `CONFIG_VIDEO_BUFFER_POOL_NUM_MAX=3` 包含一个压缩输入和两个输出描述符。
- `CONFIG_VIDEO_MP4_SAMPLE_KIB` 默认 256；三块预读槽共 768 KiB，另有
  SPS/PPS 输入区、24 KiB 解封装工作区和 16 KiB 文件缓存。单个样本和展开后
  的数据均不能超过输入上限。
- `CONFIG_VIDEO_PLAYER_WRITEBACK=y` 预留两块面板大小 XRGB 缓冲：480×272 共
  1,044,544 字节，480×800 共 3,072,064 字节。默认在输入像素数达到等比例缩放
  后目标像素数 7 倍时走写回，关闭并行时为 8 倍；关闭写回可固定直显并节省
  两块缓冲。
- `CONFIG_VIDEO_PLAYER_PIPELINE=y` 让写回与解码并行，增加 4 KiB 栈和少量同步
  对象。直显始终等到换帧确认后才复用旧帧。
