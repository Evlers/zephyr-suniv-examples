# video

Evlers Reel / MangoPi R3 / Lichee Nano 上的 VE 驱动示例：用原生 Suniv VE 解码
JPEG/MJPEG，经 DEFE 缩放/CSC 输出 MB32 tiled NV12/NV16；可选配置可从 FAT
SD 卡（`/SD:`）或 USB OTG U 盘（`/USB:`）读取原始 MJPEG 文件。启用 `mp4.conf`
后，`ve_mp4` 可用 minimp4 分页读取普通 MP4 的 H.264 视频，按 PTS 对齐面板
刷新时刻播放（默认双缓冲，音频轨道仅解析不播放）。

JPEG 单帧直显、写回和 MJPEG 播放均将 `frame.color_range` 设置为
`SUNIV_DISPLAY_RANGE_FULL`，保留 JPEG 的 0 至 255 亮度范围。使用同一显示
接口接入限幅视频时可指定 `SUNIV_DISPLAY_RANGE_LIMITED`，也是零初始化默认值。

## 目录

```text
drivers/video/
├── CMakeLists.txt
├── Kconfig
├── prj.conf                  # 默认启用 VE、显示和 Shell
├── mp4.conf                  # 可选 MP4/AVC 播放器，需同时启用文件系统
├── fat_sd.conf               # 可选：/SD: FAT 文件播放
├── usb_host.conf             # 可选：/USB: USB host 文件播放（/SD: 只读）
├── usb_msc.conf              # 可选：USB MSC Device，电脑写入 /SD:
├── boards/                   # 板级 overlay/conf（面板、VE 使能、USB host/device）
├── src/
│   ├── main.c                # 初始化播放线程和 USB Host/Device，打印命令提示
│   ├── common/               # 设备、显示互斥、缩放与计时
│   ├── ve/                   # `ve` 诊断命令
│   ├── jpeg/                 # `ve_jpeg` 单帧解码与 DEFE 写回测试
│   ├── player/               # `ve_mp4` 播放、定位、统计与视频队列
│   └── mjpeg/                # `ve_mjpeg` 连续播放、读取、预读与命令
└── tools/
    └── gen_ve_assets.py      # 生成内置 JPEG/MJPEG 测试素材
```

## 构建

支持以下板卡，`boards/` 下的配置由 Zephyr 按板卡自动应用：

| 板卡 | 面板 | 板级覆盖 |
| --- | --- | --- |
| `evlers_reel/f1c100s` | 480x800 RGB565 | `boards/evlers_reel_f1c100s.conf` 打开 P0397BR009 面板初始化（板级 DT 已使能 VE/display） |
| `mangopi_r3/f1c200s` | 480x272 RGB565 | `boards/mangopi_r3_f1c200s.overlay` 使能 VE/display、提供时序和 DDMA 4；`.conf` 关闭无消费者的 PWM（背光常亮） |
| `lichee_nano/f1c100s` | 480x272 RGB666，RGB888 framebuffer | `boards/lichee_nano_f1c100s.overlay` 使能 VE/display、提供 RGB666 时序/格式和 DDMA 4；`.conf` 关闭 PWM |

构建使用 Zephyr 的 Python 环境；如果尚未安装 Pillow，先执行
`python3 -m pip install Pillow`。首次构建、生成脚本更新或生成文件缺失时，
CMake 会调用 `tools/gen_ve_assets.py` 生成 5 张 JPEG 和 4 组 MJPEG 流；
生成的 `jpeg_images.c/.h` 和 `mjpeg_streams.c/.h` 位于构建目录
`generated/ve/`，随固件一起编译。

默认镜像（内置测试流）：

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

SD 卡文件播放（`fat_sd.conf`，三块板均可选；R3/Nano 板级已启用 SDC0）：

```sh
# Evlers Reel（R3/Nano 替换 -b 和 -d）
west build -p always -b evlers_reel/f1c100s \
    -d build/video-sd \
    zephyr-suniv-examples/drivers/video \
    -- -DEXTRA_CONF_FILE=fat_sd.conf
```

`fat_sd.conf` 打开 `FILE_SYSTEM`、`FAT_FILESYSTEM_ELM`、`SDHC`/
`SDMMC_STACK`/`DISK_DRIVER_SDMMC`、`DISK_ACCESS` 和 `FILE_SYSTEM_SHELL`，
启动时把 SDMMC 卡以 `FS_MOUNT_FLAG_NO_FORMAT` 常驻挂载到 `/SD:`，默认读写
（不格式化），可用 `fs ls /SD:` 浏览、`fs write` / `fs cp` 写入测试文件
（`fs write` 的数据参数是十六进制字节，例如 `fs write /SD:/TEST.TXT 41 42`）。
拔卡后自动卸载，插卡后重新挂载；没有卡时内置流仍可用。

USB OTG 主机 U 盘（`usb_host.conf` + 板级 overlay）：

```sh
# Evlers Reel
west build -p always -b evlers_reel/f1c100s \
    -d build/video-usb \
    zephyr-suniv-examples/drivers/video -- \
    -DEXTRA_CONF_FILE=usb_host.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/evlers_reel_usb_host.overlay

# MangoPi R3
west build -p always -b mangopi_r3/f1c200s \
    -d build/video-r3-usb \
    zephyr-suniv-examples/drivers/video -- \
    -DEXTRA_CONF_FILE=usb_host.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/mangopi_r3_usb_host.overlay
```

`usb_host.conf` 打开 USB host（MUSB 主机控制器 + `USBH_MSC_CLASS`）、只读
MSC 磁盘驱动（`USBH_MSC_DISK`，磁盘名 `USB`）、SDHC/SDMMC 磁盘驱动和
`FILE_SYSTEM_SHELL`；自定义卷表为 `SD,USB`。Host 角色下不支持 TF 写入：
`/SD:` 与 `/USB:` 都以只读标志常驻挂载，`fs` 写操作返回 `-EROFS`。
Reel 通过 BQ24259 OTG 升压提供 VBUS，必须电池供电且 Type-C 口不能有外部
VBUS（不要同时用该口接电脑），U 盘走 OTG 转接头、串口走独立的 CH343。
Reel 启动后拔掉电脑数据线，执行 `usb on`，再接入 U 盘。用 `usb`
查看升压、Host、MSC 和挂载状态，等到 `/USB: mounted` 后再访问文件。
R3 自动启动 Host。J2 VBUS 直连 VCCIN、没有 ID 检测和升压，U 盘接 J2 时需由 J3 console
USB 或独立 5 V 供电（见 `drivers/usb_host_msc/README.md`）。支持 512 字节
逻辑扇区的 FAT16/FAT32/exFAT；播放结束或打开失败不会卸载 `/USB:`，播放中
拔盘会终止读取，后台线程检测到介质移除或更换后自动卸载旧挂载，新盘就绪后
重新挂载；`fs ls /USB:` 可浏览卷内文件。MSC 使用
READ CAPACITY(10) 和 READ(10)，不支持需要 64 位块地址的磁盘。Nano 使用
内置流或 SD 卡文件构建。

执行 `usb off` 可卸载 U 盘并停用 Host。播放、文件操作或裸盘测速占用 U 盘时
返回 `-EBUSY`，请等操作结束后再试。Reel 关闭升压后，确认 `otg=off` 再接回
电脑。R3 的直供 VBUS 保持通电。重新启动 Host 用 `usb on`。

USB OTG 设备 MSC（`usb_msc.conf` + 板级 overlay，与 USB Host 二选一）：

```sh
# Evlers Reel
west build -p always -b evlers_reel/f1c100s \
    -d build/video-usbmsc \
    zephyr-suniv-examples/drivers/video -- \
    -DEXTRA_CONF_FILE=usb_msc.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/evlers_reel_usb_device.overlay

# MangoPi R3
west build -p always -b mangopi_r3/f1c200s \
    -d build/video-r3-usbmsc \
    zephyr-suniv-examples/drivers/video -- \
    -DEXTRA_CONF_FILE=usb_msc.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/mangopi_r3_usb_device.overlay
```

`usb_msc.conf` 启用 USB Device MSC、SDHC/SDMMC、FAT 文件系统与 `fs` shell。
需要从电脑传文件时先在串口执行 `usb_msc on` 开启共享，电脑看到一个可移动
磁盘（LUN0，TF 卡 `/SD:`），可直接复制 MP4/MJPEG 资源；安全弹出/卸载后执行
`usb_msc off` 停止共享并重新挂载 `/SD:`，再用 `fs ls /SD:` 和
`ve_mjpeg file /SD:/...` 或 `ve_mp4 play /SD:/...` 测试。USB MSC 设备模式
共享期间（电脑作为 USB Host 已配置设备时），本地卷处于导出状态，文件播放
返回 `-EBUSY`；`usb_msc status` 查看状态，`usb_msc on` / `usb_msc off` 切换
共享。执行 `fs` shell 命令期间，后台线程会暂缓自动卸载或导出，命令结束后
再继续。

### MP4 文件播放

Nano 从 TF 卡播放时，需同时启用 FAT 文件系统和播放器。构建环境需提供
`zephyr-components` 模块及带 H.264 支持的 VE 驱动。

```sh
west build -p always -b lichee_nano/f1c100s \
    -d build/video-nano-mp4 \
    zephyr-suniv-examples/drivers/video \
    -- -DEXTRA_CONF_FILE="fat_sd.conf;mp4.conf"
```

Reel 从 U 盘播放 MP4 时，同时指定 USB Host 配置和板级 overlay。

```sh
west build -p always -b evlers_reel/f1c100s \
    -d build/video-reel-usb-mp4 \
    zephyr-suniv-examples/drivers/video -- \
    -DEXTRA_CONF_FILE="usb_host.conf;mp4.conf" \
    -DEXTRA_DTC_OVERLAY_FILE=boards/evlers_reel_usb_host.overlay
```

R3 使用 U 盘时，将板型换为 `mangopi_r3/f1c200s`，overlay 换为
`boards/mangopi_r3_usb_host.overlay`。带 TF 卡槽的 Reel 使用上面的 SD 卡
构建命令，将板型改为 `evlers_reel/f1c100s`，使用独立构建目录。

默认构建不分配 MP4 播放器内存。启用播放器后可调整以下配置：

- `CONFIG_VIDEO_MP4_AUTO_WRITEBACK=y` 默认按图像尺寸和内存选择路径：输入
  像素数达到等比例缩放后目标的 8 倍时优先写回 XRGB 缓冲，否则优先直显
  只读 MB32 帧；首选路径放不进内存池时尝试另一条，`ve_mp4 status` 显示
  `path=direct` 或 `path=wb`。
- `CONFIG_VIDEO_MP4_WRITEBACK=y` 强制写回；两个写回选项均关闭时强制直显。
  `bench` 固定直显，`wb` 固定写回后上屏，`check` 只写回并计算 CRC。
- `CONFIG_VIDEO_MP4_ARENA_MIB` 默认 13 MiB，直显只使用解码器工作区；写回从
  同一池尾部分配 RGB 缓冲（每块目标宽 × 高 × 4 字节 + 32 字节保护区，按
  32 字节对齐），空间不足返回 `-ENOSPC`。
- `CONFIG_VIDEO_MP4_SAMPLE_KIB` 限制单帧压缩数据大小，默认 256 KiB；异步
  预读保留三个压缩帧槽，另有 24 KiB 解封装工作区和 16 KiB 文件缓存。

## 用 ffmpeg 制作和打包播放文件

### H.264 视频封装为 MP4

`ffmpeg -hide_banner -i input.mp4` 的 `Video:` 行可确认编码格式：
`h264 (Main) (avc1)` 可直接播放，`hevc` 等需先转码。MP4 是容器，播放时
CPU 解析 MP4 和切片头，VE 解码 AVC 图像。以下命令使用带 libx264 的 FFmpeg，
适用于方形像素的逐行源片，输出逐行 8 位 4:2:0、闭合 GOP 和单组 SPS/PPS。
不需要音频时将 `-c:a aac -b:a 128k` 改为 `-an`。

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

复制输出文件到存储设备根目录后执行 `ve_mp4 play /SD:/nano.mp4`（或
`/USB:/reel.mp4`）。`ve_mp4 status` 查看输出帧数和错误码。码率限制不能保证
单帧小于 256 KiB；遇到 `-EMSGSIZE` 可提高 CRF、降低分辨率或调整
`CONFIG_VIDEO_MP4_SAMPLE_KIB`。

**VE 0x1663 色度兼容编码**

高饱和色块边缘可能触发 8×8 色度帧内平面预测偏差，VE 不报错且可能影响后续
参考帧。可控片源可用普通 libx264 把每个宏块行放进独立切片：按最终编码高度
设置 `slices=ceil(高度/16)` 和 `sliced-threads=0`（480×270/272 取 17，
480×800 取 50，1280×720 取 45，1920×1080 取 68）。每幅图像最多 68 个切片，
切片增加码流开销和 VE 启动次数；已有片源需重新编码才能改变切片边界。

### 原始 MJPEG 基本流

`ve_mjpeg file` 只接受**原始 MJPEG 基本流**（连续拼接的 baseline JPEG 帧），
不解析 AVI/MP4 等容器，也没有音频播放。用 ffmpeg 转码并通过 `-f mjpeg`
打包为 `.mjpg` 文件：

```sh
# R3 / Nano 面板为 480x272；Evlers Reel 改为 W=480 H=800
W=480; H=272
ffmpeg -i input.mp4 -an \
    -vf "fps=25,scale=${W}:${H}:force_original_aspect_ratio=decrease:force_divisible_by=2,pad=${W}:${H}:(ow-iw)/2:(oh-ih)/2:color=black" \
    -c:v mjpeg -pix_fmt yuvj420p -q:v 4 -huffman default -f mjpeg clip.mjpg
```

- `-f mjpeg` 输出原始拼接帧流，文件名用 `.mjpg`；不要用 `-c copy` 从 MP4/AVI
  直接复制，硬件不解析容器。`-an` 去掉音频。
- `-vf` 按面板宽高缩放并补黑边；需要裁切填满屏幕时改用
  `scale=${W}:${H}:force_original_aspect_ratio=increase,crop=${W}:${H}`。
  宽高使用偶数；建议输出不超过面板分辨率（R3/Nano 480x272，Reel 480x800），
  源帧也不要超过 2048x2048 和输出缓冲上限。
- `-pix_fmt yuvj420p` 是 4:2:0 baseline；`yuvj422p`/`yuvj444p` 对应 4:2:2/4:4:4
  （带宽更大）。`-q:v` 为 2（最好）到 31（最差），建议 4–8；每帧压缩后须小于
  256 KiB，超出时降低分辨率或增大 `-q:v`。`-huffman default` 使用标准
  Huffman 表。
- 打包到存储：把 `clip.mjpg` 复制到 FAT16/FAT32 SD 卡根目录或子目录（R3/
  Nano，`/SD:`）或 FAT16/FAT32/exFAT U 盘（Reel/R3，`/USB:`）。例如
  `cp clip.mjpg /media/$USER/SDCARD/clip.mjpg && sync`。板端执行
  `ve_mjpeg file /SD:/clip.mjpg loops 1`（或 `/USB:/clip.mjpg`）；多个片段
  作为多个独立 `.mjpg` 文件分别播放即可。

## 命令

`ve info` 和 `ve reset` 由本示例注册；启用 VE 驱动的其他应用可直接调用
`suniv_ve_get_info()` 和 `suniv_ve_reset()`。

```text
ve info                              # 驱动状态：版本/PLL_VE/SRAM C1/中断计数
ve reset                             # 复位 VE 并重读版本，播放期间返回忙
usb on | off | status                # 开启、关闭或查询 USB Host（usb_host.conf 构建）
ve_jpeg list                         # 列出内置单帧测试图
ve_jpeg decode <index> [layer N]     # 解码并显示单帧（默认 LAYER0）
ve_jpeg wb <index> [dst_w dst_h]     # 解码后经 DEFE 写回 ARGB8888 并自检
ve_mp4 play /SD:/clip.mp4 [ms]       # 从起点或指定毫秒位置之前最近的同步帧播放
ve_mp4 bench /SD:/clip.mp4 [ms]      # MB32 直显，不按 PTS 限帧
ve_mp4 wb /SD:/clip.mp4 [ms]         # XRGB 写回后显示，不按 PTS 限帧
ve_mp4 check /SD:/clip.mp4 [ms]      # 解码并累计 DEFE 写回 CRC，不显示或等待帧时钟
ve_mp4 pause                         # 暂停，保留当前画面
ve_mp4 resume                        # 恢复播放
ve_mp4 seek <ms>                     # 按轨道解码时间定位，重新建立参考帧
ve_mp4 stop                          # 异步停止并释放文件与显示图层
ve_mp4 status                        # 当前状态和最近一次任务的结果
ve_mjpeg list                        # 列出内置 MJPEG 流及预计帧数/坏帧数
ve_mjpeg play <index|name> [layer N] [fps N] [loops N]
ve_mjpeg file <path> [layer N] [fps N] [loops N]
ve_mjpeg stop                        # 请求停止，立即返回
ve_mjpeg status                      # 状态、帧计数、错误计数、最近帧、实际速率
ve_mjpeg bench [blocks] [iters]      # 仅 USB Host，空闲时顺序读取 U 盘测速
```

`play`/`file` 参数（按 `键 值` 顺序，可省略）：

- `layer`：0..3，默认 0（替换 LAYER0 扫描源；1..3 为叠加层）；
- `fps`：0..120，默认 15；`0` 表示不节流，按显示同步速度尽快播放；
- `loops`：0..100000，默认 0（持续循环，直到 `stop` 或出错退出）；`1` 为播放一遍；
- `ve_mjpeg stop` 只置停止请求，当前解码/显示操作完成后 worker 才回到 idle，
  可用 `ve_mjpeg status` 查看 `state=stopping`/`idle`；
- MJPEG 播放期间执行 `ve_jpeg decode` 或 `ve_jpeg wb` 会返回 `-EBUSY`，
  需先 `stop` 并等待 `idle`。

无存储卡自测示例：

```text
ve_mjpeg list
ve_mjpeg play anim420 loops 3
ve_mjpeg status
ve_mjpeg play nodht loops 2
ve_mjpeg play recover loops 2
ve_mjpeg play mixed loops 2
ve_mjpeg stop
```

`anim420` 6 帧全部正常；`nodht` 缺少 DHT 时使用默认 Huffman 表；`recover`
通过 resync 跳过截断帧和损坏标记帧；`mixed` 的帧包含 4:2:0、4:2:2、4:4:4
混排，显示布局在 NV12-tiled/NV16-tiled 间切换。文件播放使用
`ve_mjpeg file /SD:/clip.mjpg loops 1` 或 `ve_mjpeg file /USB:/clip.mjpg loops 1`。

## 内置测试图（单帧）

| index | 名称 | 尺寸 | 采样 | 文件大小 |
| --- | --- | --- | --- | --- |
| 0 | bars_480x800_420 | 480x800 | 4:2:0 | 71988 B |
| 1 | bars_320x240_420 | 320x240 | 4:2:0 | 15040 B |
| 2 | bars_200x100_420 | 200x100 | 4:2:0 | 5672 B |
| 3 | bars_160x120_422 | 160x120 | 4:2:2 | 6922 B |
| 4 | bars_160x120_444 | 160x120 | 4:4:4 | 7897 B |

图案为 8 条彩条、1 像素白边和 32 像素白网格。`ve_jpeg decode` 保持上一帧显示，
在空闲缓冲上解码，完成后经 `suniv_display_present_scaled()` 显示，并打印输出
布局及亮度/色度平面的 CRC-32 校验值；单帧命令解码前清零空闲缓冲（MJPEG 播放
不清零）。

`ve_jpeg wb` 解码后停止显示流，调用 `suniv_display_writeback_scaled()` 让 DEFE
缩放/CSC 写回 ARGB8888 缓冲（不经过 DEBE 合成，也不依赖面板显示）。目标区按
32 字节对齐并带前后哨兵，越界返回 `-EOVERFLOW`；写回成功后打印耗时、CRC-32
校验值和 8 个彩条取样点颜色，颜色不符时打印 `colors=MISMATCH` 并返回
`-EILSEQ`。省略 `dst_w dst_h` 时按源尺寸 1:1 写回，指定时验证缩放（最大
1280x1280）；`retval` 可查询上一条命令返回值。

## 内置 MJPEG 流

| 名称 | 字节数 | 帧数 | 注入坏帧 | 内容 |
| --- | --- | --- | --- | --- |
| `anim420` | 26029 | 6 | 0 | 160x120 4:2:0 动画（移动方块、进度条、彩条相位、帧指示块） |
| `nodht` | 15026 | 4 | 0 | 160x120 4:2:0，去掉所有 DHT 段，验证默认 Huffman 表 |
| `recover` | 24407 | 4 | 2 | 前后垃圾字节、正常帧、截断帧、损坏标记帧、正常帧（含 4:2:2） |
| `mixed` | 23121 | 5 | 0 | 160x120 的 4:2:0 / 4:2:2 / 4:4:4 单帧混排 |

## 说明与限制

- **MP4**：支持前置或尾置 `moov`、`avc1`、单组 SPS/PPS、I/P/B 帧和可变帧率；
  播放第一条 AVC 轨道，音频仅解析不播放。暂不处理分片 MP4、加密、编辑列表、
  音视频同步和动态参数集切换；定位使用媒体 DTS，目标同步帧须为 IDR。
  `ve_mp4 status` 报告帧数、定位起点、丢弃帧、解封装/读取/解码/写回/显示
  耗时、帧间隔和写回 CRC 等统计，各阶段可重叠，不能直接相加估算帧率。
- **MJPEG 封装**：原始 MJPEG 基本流（连续拼接的 baseline JPEG 帧，每帧
  `SOI..EOI`），对应常见 `.mjpg`/`.mjpeg` 文件；不解析 AVI/RIFF、MP4/MOV 或
  带音频容器。
- **JPEG**：基线 DCT（SOF0）、8 位精度、3 分量、4:2:0 / 4:2:2 / 4:4:4、单个
  三分量交错扫描；Cb 和 Cr 共用一套量化表和 DC、AC Huffman 表。缺失 DHT 时用
  JPEG Annex K 默认表补齐。渐进式、算术编码、非交错扫描、4:2:2T、缺少 DQT、
  零量化系数、空扫描或缺失 EOI 的帧会被拒绝。
- **尺寸与缓冲**：驱动单帧上限 2048x2048；应用使用两块 480x800 NV16 上限的
  解码输出缓冲（各 768,000 字节），更大帧返回 `-ENOSPC`。压缩帧最大 256 KiB，
  超过按 `TOO_LARGE` 丢弃并重同步。另有 256 KiB 帧读取缓冲和覆盖同一上限的
  ARGB8888 写回缓冲（约 1.46 MiB）；启用文件系统时预读另占 4 个 16 KiB 数据块
  和 4 KiB 线程栈。MP4 播放器使用独立的 `CONFIG_VIDEO_MP4_ARENA_MIB` 工作区
  （默认 13 MiB）。
- **显示**：帧间不调用 `scaled_stop()`/`display_blanking_off()` 重来，切换
  显示缓冲时等待 VSYNC 装载完成，避免每帧黑闪；正常结束或 `stop` 后保持最后
  显示帧和 DEFE 流，下一次播放或单帧显示自动选另一块缓冲接续。相同图层、源
  布局、色彩范围和目标矩形的连续帧只更新 DEFE 地址并等待新的消隐。
- **恢复与错误**：帧扫描器支持分块输入、EOF、坏帧后重同步，跳过 APPn/EXIF
  缩略图中的 SOI/EOI 以及熵数据中的 FF00/RSTn/填充 FF。帧格式错误、缓冲不足
  及可恢复码流错误会跳过当前帧；超时、复位失败、缓存同步失败、显示或文件
  读写错误会终止当前任务。即使 `loops 0`，若 EOF 时本轮没有成功显示任何帧，
  播放器也会退出并保留错误码（无具体错误时报告 `-ENODATA`）。
- **驱动接口**：`suniv_ve_jpeg_decode()` 解码一帧 baseline JPEG；输入/输出
  区域不能重叠，源缓冲需 16 字节对齐，MB32 输出需 1024 字节对齐，解码前后
  负责缓存维护，缓存同步失败返回 `-EFAULT`。VE 初始化或复位读到版本
  `0x0000`/`0xffff` 视为失败；解码错误或超时触发硬件复位，复位失败后解码
  和查询返回 `-ENODEV`，直到 `ve reset` 成功。`suniv_ve_mjpeg_scan_frame()`
  是与硬件无关的流式扫描器，供驱动、示例和 host 测试共用。
- **状态与测速**：`ve_mjpeg status` 报告解码/显示帧数、解码错误、截断/畸形/
  超长帧、resync、跳过字节、显示/IO 错误、循环数、最近帧几何/布局/解码时间
  和 `fps_x10`。`avg_read_us`/`avg_scan_us` 按调用统计，`avg_decode_call_us`
  按全部解码调用（含失败帧）统计，`avg_decode_us`/`avg_present_us` 按成功帧
  统计；累计字节和微秒使用 64 位计数，各项不可直接相加估算帧率。
  `usb` 或 `usb status` 报告控制器、Host、MSC 和挂载状态。
  `ve_mjpeg bench` 在 U 盘中部顺序读取指定块数
  （1–64）和次数（1–1000），绕过 FAT，仅空闲时可用，介质被移除或更换时终止。
- **存储**：文件播放需要 `fat_sd.conf`（`/SD:`）、`usb_msc.conf`（`/SD:`）
  或 `usb_host.conf`（`/SD:`、`/USB:`）构建；`/SD:` 默认读写，`usb_host.conf`
  构建中 `/SD:` 与 `/USB:` 只读。无介质或挂载失败时错误记录在
  `ve_mjpeg status`，不影响内置流。挂载失败会回滚本次 FatFs 注册和磁盘引用；
  打开失败、正常结束、`stop` 或读写错误只停止预读、关闭句柄并释放卷引用，
  不卸载常驻卷。后台线程处理拔卡、U 盘移除/更换后的重新挂载；USB MSC 设备
  模式下共享给电脑期间本地卷卸载，停止共享或拔出 USB 后重新挂载。
  帧率受存储吞吐、解码和屏幕刷新率限制，`fps 0` 不额外休眠。
