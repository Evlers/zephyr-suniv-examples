# MP4 视频播放器

`video_player` 从文件读取 MP4，用 minimp4 分页读取索引，通过 Zephyr Video M2M
队列送入 AVC 硬件解码器，按视频 PTS 在面板上播放。选择第一条 AVC 轨道，
忽略音频。支持普通 MP4 的 `avc1`、逐行 8 位 4:2:0、单组 SPS/PPS，以及
1、2、4 字节 NAL 长度字段。分片 MP4、多组参数集、HEVC、音频与音画同步、
旋转/编辑列表处理及图形界面不在本示例范围内，详见“支持范围与限制”。

## 目录

```text
applications/video_player/
├── CMakeLists.txt
├── Kconfig
├── prj.conf                  # 默认：FAT/SD + Video M2M，17 MiB AVC 池
├── usb_host.conf             # 可选：USB Host 文件播放（TF 只读）
├── usb_msc.conf              # 可选：USB MSC Device，电脑写入 TF
├── decoder.dtsi              # ve_video 设备 overlay
├── boards/                   # 板级 overlay/conf
└── src/
    ├── main.c                # `player` 命令与启动
    ├── player.c/.h           # 播放、定位、停止与 PTS 时钟
    ├── decoder.c             # 样本读取/NAL 展开与 Video M2M 解码
    ├── presenter.c           # 写回/显示任务的异步提交与确认
    └── display.c             # 面板适配与 direct/wb 显示
```

公共的 MP4 读取、AVC 样本 NAL 长度归一化、文件缓冲和 USB 辅助代码位于
[common/video](../../common/video)。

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
选择 USB Host 角色时不支持 TF/DDR 写入：`/SD:` 与 `/USB:` 卷都以只读标志
常驻挂载，`fs` 写操作返回 `-EROFS`。`CONFIG_FILE_SYSTEM_SHELL=y` 提供 `fs`
命令浏览卷，后台线程在拔卡或更换 U 盘后自动卸载旧挂载并重新挂载。

默认构建（未选择 USB Host）中 `/SD:` 以读写方式常驻挂载。需要从电脑传文件到
TF 卡时选择 USB MSC Device 配置（与 USB Host 二选一）：

```sh
# MangoPi R3
west build -p always -b mangopi_r3/f1c200s -d build/player-r3-usbmsc \
    zephyr-suniv-examples/applications/video_player -- \
    -DEXTRA_CONF_FILE=usb_msc.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/mangopi_r3_usb_device.overlay

# Evlers Reel：板型换为 evlers_reel/f1c100s，overlay 换为
# boards/evlers_reel_usb_device.overlay。
```

设备模式下电脑看到一个可移动磁盘（LUN0，对应 TF 卡 `/SD:`）。复制 MP4 后
安全弹出/卸载，在串口执行 `usb_msc off`（或拔掉 OTG 线）停止共享并将 `/SD:`
重新挂载回板端，随后用 `fs ls /SD:` 确认文件并 `player play /SD:/clip.mp4`。
USB MSC 设备模式共享期间（电脑作为 USB Host 已配置设备时），本地卷处于导出
状态，`player play` 返回 `-EBUSY`；`usb_msc status` 查看状态，`usb_msc on`
重新开启共享。执行 `fs` shell 命令期间，后台线程会暂缓自动卸载或导出，命令
结束后再继续。切换 USB 角色需要重新构建。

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
- `fs ls /` 列出卷，`fs ls /SD:` 或 `fs ls /USB:` 浏览文件，`fs cat`
  读取文件；默认/设备构建的 `/SD:` 可读写，USB Host 构建的 `/SD:` 与 `/USB:`
  为只读挂载，写入、创建和删除返回 `-EROFS`。
- USB MSC 设备构建提供 `usb_msc on | off | status` 控制共享与本地重新挂载。
- `status` 显示状态、返回值、已显示帧数、总样本数、定位起点 `first`、尺寸、
  显示路径和统计。正常播完为 `state=idle result=0`，主动停止通常返回
  `-ECANCELED`。`position_ms` 使用轨道原始 PTS，未套用 MP4 编辑列表。
  `discarded` 在同一播放任务内累计 IDR 处被丢弃的待显示帧；定位会重新打开
  解码流，但此前已显示和丢弃的计数仍保留。未定位且正常播完时
  `frames + discarded` 应等于 `samples`。`frames`、`fps`、`max_interval_us`、
  `fence_us` 和各阶段平均耗时用于分析播放与显示性能；各统计不可直接相加
  估算帧率。
- 只改容器不能消除色度预测偏差；对梯度较大的受控素材，建议按宏块行切片，
  参见[驱动示例的片源制作说明](../../drivers/video/README.md)。

## 支持范围与限制

- 容器与解封装：经典非分片、未加密 MP4；最多 4 条轨道、8 个 `mdat` 区间，
  每条轨道单组 sample description。拒绝 `moof`/`mvex` 分片、`stz2` 紧凑样本表、
  `encv`/`enca` 加密条目。不解析 `elst` 编辑列表，只使用轨道原始 DTS/PTS；
  不应用 `tkhd` 旋转矩阵，旋转过的片源需先转码为正向画面。
- 视频码流：只选择 `avc1` 轨道，解码器支持逐行 8 位 4:2:0 的 Baseline、Main
  和 High 子集；隔行、自定义缩放矩阵等不接受（完整范围见
  [zephyr-suniv 的驱动说明](https://github.com/Evlers/zephyr-suniv/blob/main/drivers/video/README.zh-CN.md)）。
  只取 avcC 中第一组 SPS/PPS，出现第二组返回 `-ENOTSUP`；NAL 长度支持 1、2、
  4 字节，3 字节拒绝。可见尺寸不超过 1920×1088 且宽高为偶数；每个访问单元至少
  含一个类型 1 或 5 的切片 NAL。HEVC、AV1、VP9 和 MPEG-4 Part 2 均不支持。
- 音频、字幕与附加轨道被忽略，不实现音画同步。MJPEG/JPEG 播放不在本示例内；
  MP4 内的 JPEG 轨道也不支持。
- 单帧压缩数据及展开为 4 字节 NAL 长度后的数据均不得超过
  `CONFIG_VIDEO_MP4_SAMPLE_KIB`；超限或畸形样本终止本次播放。
- 显示：按比例适配并居中到面板，缩放尺寸由整数除法计算；矩形外区域不由
  播放器绘制。写回路径使用面板大小的双 XRGB 缓冲，源与目标的面积阈值见下文。
  大尺寸强缩放是否选择直显/写回只基于面积启发式，不测量实际带宽。

## 配置与内存

- `CONFIG_VIDEO_SUNIV_M2M_ARENA_MIB` 默认 17 MiB，适用于 1080p、`D=2` 配置；
  `D=4` 至少 25 MiB，实际容量以 `suniv_ve_h264_probe()` 返回的
  `workspace_bytes` 为准。
- `CONFIG_VIDEO_SUNIV_M2M_SURFACES` 必须保持为 2，为播放器提供双缓冲；
  `CONFIG_VIDEO_BUFFER_POOL_NUM_MAX` 至少为 3，包含一个压缩输入和两个输出
  描述符（两处约束都有编译期断言）。
- `CONFIG_VIDEO_MP4_SAMPLE_KIB` 默认 256；三块预读槽共 768 KiB，另有
  SPS/PPS 输入区、24 KiB 解封装工作区和 16 KiB 文件缓存。单个样本和展开后
  的数据均不能超过输入上限。
- `CONFIG_VIDEO_PLAYER_WRITEBACK=y` 预留两块面板大小 XRGB 缓冲：480×272 共
  1,044,544 字节，480×800 共 3,072,064 字节。默认在输入像素数达到等比例缩放
  后目标像素数 7 倍时走写回，关闭并行时为 8 倍；关闭写回可固定直显并节省
  两块缓冲。
- `CONFIG_VIDEO_PLAYER_PIPELINE=y` 让写回与解码并行，增加 4 KiB 栈和少量同步
  对象。直显始终等到换帧确认后才复用旧帧。关闭并行后写回与解码仍可工作，
  但每帧同步等待；`CONFIG_VIDEO_PLAYER_WRITEBACK=n` 时构建为固定直显。
- `CONFIG_FS_FATFS_READ_ONLY=y` 不是本示例的必需配置：播放器只用 `FS_O_READ`
  打开文件，不执行写入或创建；`/SD:` 默认需要支持 `fs` shell 和 USB MSC
  写入，USB Host 构建通过挂载只读标志限制本地写入。需要底层 FatFs 也裁剪
  写路径时可在该模块自身修复并启用。
