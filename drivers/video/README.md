# video — VE 驱动示例

在 Reel、R3 或 Nano 上用原生 VE 接口解码 JPEG、MJPEG 和 H.264。
默认镜像含测试素材，无需存储卡。MP4 模式只播放画面，需要 AAC 和音画同步时请用
[video 应用](../../applications/video/README.md)。

## 代码结构

```text
drivers/video/
├── boards/                # 面板、VE 和 USB 的板级配置
├── src/
│   ├── main.c             # 初始化播放器和存储
│   ├── common/            # 共享显示资源、缩放和计时
│   ├── ve/                # ve 设备信息与复位
│   ├── jpeg/              # ve_jpeg 单帧解码与 DEFE 写回
│   ├── mjpeg/             # ve_mjpeg 连续帧读取、预读和播放
│   └── player/            # ve_mp4 播放、定位和视频队列
└── tools/gen_ve_assets.py # 生成内置 JPEG 和 MJPEG 素材
```

单帧解码从 [jpeg_cmds.c](src/jpeg/jpeg_cmds.c) 开始。连续播放分别看
[mjpeg_player.c](src/mjpeg/mjpeg_player.c) 和 [mp4_player.c](src/player/mp4_player.c)。
MP4 文件读取和 AVC 样本处理与应用共用 [common/video](../../common/video)。

## 构建

在工作区根目录构建。生成内置素材需要 Pillow，可在 Zephyr 的 Python 环境执行
`python3 -m pip install Pillow`。

```sh
# Evlers Reel
west build -p always -b evlers_reel/f1c100s \
    -d build/video \
    zephyr-suniv-examples/drivers/video

# MangoPi R3
west build -p always -b mangopi_r3/f1c200s \
    -d build/video-r3 \
    zephyr-suniv-examples/drivers/video

# Lichee Nano
west build -p always -b lichee_nano/f1c100s \
    -d build/video-nano \
    zephyr-suniv-examples/drivers/video
```

## 内置素材

```text
ve info
ve_jpeg list
ve_jpeg decode 1
ve_jpeg wb 1 320 240
ve_mjpeg list
ve_mjpeg play anim420 loops 1
ve_mjpeg status
```

- `ve_jpeg decode <index> [layer N]` 显示彩条。`ve_jpeg wb <index> [dst_w dst_h]`
  将图像写回内存并检查颜色，不依赖面板。省略尺寸时按原图写回。
  每边最大 1280 像素，目标总像素数还受写回缓冲限制。`retval` 可查看返回值。
- `ve_mjpeg play <index|name> [layer N] [fps N] [loops N]` 播放内置流。
  `nodht` 演示缺失 Huffman 表的处理，`recover` 含故意损坏的帧，`mixed` 切换色度采样格式。
- `layer` 为 0–3，默认 0。`fps` 为 0–120，默认 15，0 表示不限速。
  `loops` 为 0–100000，默认 0（循环播放）。切换到单帧命令前执行 `ve_mjpeg stop`，
  等待 `ve_mjpeg status` 显示 `idle`。仅空闲时可执行 `ve reset`。

## 从文件播放

在构建命令末尾追加 `-- -DEXTRA_CONF_FILE=fat_sd.conf` 即可从 TF 卡播放 MJPEG。
其他模式按下表替换配置并追加板级 overlay。每种配置使用独立构建目录。

| 介质 | `-DEXTRA_CONF_FILE` | `-DEXTRA_DTC_OVERLAY_FILE` |
|---|---|---|
| TF 卡，三块板均可用 | `fat_sd.conf` | 无 |
| Reel / R3 接 U 盘 | `usb_host.conf` | `boards/evlers_reel_usb_host.overlay` 或 `boards/mangopi_r3_usb_host.overlay` |
| 电脑通过 USB 写入 TF 卡 | `usb_msc.conf` | `boards/evlers_reel_usb_device.overlay` 或 `boards/mangopi_r3_usb_device.overlay` |

用 `ve_mjpeg file /SD:/clip.mjpg fps 25 loops 1` 播放 TF 卡文件，U 盘路径改为 `/USB:/clip.mjpg`。
播放 MP4 时再加 `mp4.conf`，用引号包住分号分隔的配置文件名。

### Nano 从 TF 卡播放 MP4

```sh
west build -p always -b lichee_nano/f1c100s \
    -d build/video-nano-mp4 \
    zephyr-suniv-examples/drivers/video \
    -- -DEXTRA_CONF_FILE="fat_sd.conf;mp4.conf"
```

用 `fs ls /SD:/` 查看文件。TF 卡默认读写，挂载失败时不会格式化。

### Reel 从 U 盘播放 MP4

```sh
west build -p always -b evlers_reel/f1c100s \
    -d build/video-reel-usb-mp4 \
    zephyr-suniv-examples/drivers/video -- \
    -DEXTRA_CONF_FILE="usb_host.conf;mp4.conf" \
    -DEXTRA_DTC_OVERLAY_FILE=boards/evlers_reel_usb_host.overlay
```

- Reel 使用电池和独立串口。拔掉电脑 Type-C 数据线后执行 `usb on`，再接入 U 盘。
  用 `usb status` 确认挂载后执行 `ve_mp4 play /USB:/reel.mp4`。
  接回电脑前先停止播放、执行 `usb off`，确认 `otg=off`。
- R3 自动启动 Host。J2 直连供电，使用 J3 或独立 5 V 电源，详见
  [USB Host 接线](../usb_host_msc/README.md)。Host 模式下 `/SD:` 和 `/USB:` 均只读。
- 在 USB MSC 设备模式下，`usb_msc on` 将 TF 卡交给电脑。复制后安全弹出，
  再执行 `usb_msc off`。用 `usb_msc status` 确认本地卷已挂载。

### MP4 命令

```text
ve_mp4 play /SD:/clip.mp4 [ms]       # 从起点或指定毫秒位置之前最近的同步帧播放
ve_mp4 bench /SD:/clip.mp4 [ms]      # MB32 直显，不按 PTS 限帧
ve_mp4 wb /SD:/clip.mp4 [ms]         # XRGB 写回后显示，不按 PTS 限帧
ve_mp4 check /SD:/clip.mp4 [ms]      # 解码并累计 DEFE 写回 CRC，不显示或等待帧时钟
ve_mp4 pause                         # 暂停，保留当前画面
ve_mp4 resume                        # 恢复播放
ve_mp4 seek <ms>                     # 按轨道解码时间定位，重新建立参考帧
ve_mp4 stop                          # 异步停止并释放文件与显示图层
ve_mp4 status                        # 当前状态和最近一次任务的结果
```

`play` 按时间戳播放。`bench`、`wb` 和 `check` 不限帧率，适合比较直显、写回和校验路径。
支持非分片、未加密的 `avc1`、单组 SPS/PPS 和 I/P/B 帧。定位按媒体 DTS 选择 IDR，
不处理编辑列表。

- `CONFIG_VIDEO_MP4_AUTO_WRITEBACK` 默认自动选择路径。`ve_mp4 status` 显示
  `path=direct` 或 `path=wb`。可用 `CONFIG_VIDEO_MP4_WRITEBACK=y` 强制写回。
- `CONFIG_VIDEO_MP4_ARENA_MIB` 默认 13 MiB，写回缓冲也占用该池。出现 `-ENOSPC` 时
  可降低分辨率、减少参考帧或增大内存池。

## 制作片源

### H.264 视频封装为 MP4

以下命令使用带 libx264 的 FFmpeg，输出逐行 8 位 4:2:0 视频并去除音轨。

**Reel 竖屏片源**

```sh
ffmpeg -n -i input.mp4 -map 0:v:0 -an \
    -vf "scale=480:800:force_original_aspect_ratio=decrease:force_divisible_by=2:flags=lanczos,pad=480:800:(ow-iw)/2:(oh-ih)/2:black,setsar=1" \
    -c:v libx264 -preset veryfast -profile:v main -pix_fmt yuv420p -crf 26 \
    -x264-params "bframes=1:b-pyramid=none:b-adapt=0:ref=1:keyint=60:scenecut=0:slices=50:sliced-threads=0:weightp=0:weightb=0" \
    -movflags +faststart reel.mp4
```

**Nano 和 R3**

面板原生为 480×272，无需旋转。以下命令将 16:9 视频缩放为 480×270，
2:1 视频缩放为 480×240，播放时由显示层居中。

```sh
ffmpeg -n -i input.mp4 -map 0:v:0 -an -map_metadata -1 \
    -vf "scale=480:272:force_original_aspect_ratio=decrease:force_divisible_by=2:flags=lanczos,setsar=1" \
    -c:v libx264 -preset veryfast -profile:v main -pix_fmt yuv420p \
    -crf 20 -maxrate 2200k -bufsize 2200k \
    -x264-params "bframes=2:b-adapt=0:ref=3:slices=2:scenecut=0:keyint=48:open-gop=0:weightp=0:weightb=0" \
    -movflags +faststart nano.mp4
```

复制到 TF 卡根目录后执行 `ve_mp4 play /SD:/nano.mp4`，用 `ve_mp4 status` 查看帧数和错误码。
限码率无法保证单帧小于 256 KiB。遇到 `-EMSGSIZE` 时提高 CRF、降低分辨率或调整 `CONFIG_VIDEO_MP4_SAMPLE_KIB`。

**VE 0x1663 色度兼容编码**

高饱和色块边缘可能触发 8×8 色度帧内平面预测偏差，VE 不报错且可能影响后续
参考帧。可控片源可用普通 libx264 把每个宏块行放进独立切片：按最终编码高度
设置 `slices=ceil(高度/16)` 和 `sliced-threads=0`（480×270/272 取 17，
480×800 取 50，1280×720 取 45，1920×1080 取 68）。每幅图像最多 68 个切片，
切片增加码流开销和 VE 启动次数；已有片源需重新编码才能改变切片边界。

### 原始 MJPEG 基本流

`ve_mjpeg file` 读取连续拼接的基线 JPEG 帧，不接受 AVI、MOV 或 MP4 容器。

```sh
# R3 / Nano 面板为 480x272；Evlers Reel 改为 W=480 H=800
W=480; H=272
ffmpeg -i input.mp4 -an \
    -vf "fps=25,scale=${W}:${H}:force_original_aspect_ratio=decrease:force_divisible_by=2,pad=${W}:${H}:(ow-iw)/2:(oh-ih)/2:color=black" \
    -c:v mjpeg -pix_fmt yuvj420p -q:v 4 -huffman default -f mjpeg clip.mjpg
```

- 每帧压缩数据上限为 256 KiB。出现 `TOO_LARGE` 时增大 `-q:v` 或降低分辨率。
  解码输出还受示例缓冲容量限制，建议按面板尺寸制作。
- JPEG 支持 8 位三分量交错扫描及 4:2:0、4:2:2、4:4:4 采样，不支持渐进式。
  播放时会跳过可恢复的坏帧。整轮没有成功显示任何帧时，即使 `loops 0` 也会退出。
- USB Host 空闲时可用 `ve_mjpeg bench [blocks] [iters]` 绕过文件系统顺序读盘，
  块数 1–64，次数 1–1000。
