# video — MP4 命令行播放器

`video` 从文件读取 MP4，通过 zephyr-components 的 MP4 解封装库
（minimp4 派生）分页读取索引，送入 Zephyr Video M2M 硬件解码器，按视频 PTS
在面板上播放。选择第一条 AVC 轨道，并在
板载内部 codec 可用时播放第一条 AAC-LC 音轨，以音频为主时钟进行音画同步。
支持普通 MP4 的 `avc1`、逐行 8 位 4:2:0、单组 SPS/PPS、1/2/4 字节 NAL
长度字段，以及简单单段 `edts/elst` 编辑列表。分片 MP4、多组参数集、HEVC、
多条音轨/字幕及图形界面不在本示例范围内，详见“支持范围与限制”。

## 目录

```text
applications/video/
├── CMakeLists.txt
├── Kconfig
├── prj.conf                  # 默认：FAT/SD + Video M2M、codec DAC、AAC 解码
├── usb_host.conf             # 可选：USB Host 文件播放（TF 只读）
├── usb_msc.conf              # 可选：USB MSC Device，电脑写入 TF
├── decoder.dtsi              # ve_video 设备 overlay
├── boards/                   # 板级 overlay/conf
└── src/
    ├── main.c                # 启动初始化与提示
    ├── shell.c               # `video` 命令解析与状态输出
    ├── player.c/.h           # 播放任务、定位、暂停、音画同步与状态
    ├── audio/                # 音频模块
    │   ├── audio.c/.h        # 对外门面、生命周期、共享错误与统计汇总
    │   ├── audio_stream.c/.h # MP4/AAC 解码工作线程与 64 KiB PCM ring
    │   ├── audio_output.c/.h # codec DAC DMA、暂停静音/淡入淡出与主时钟
    │   └── audio_internal.h  # 音频模块内部共享接口
    └── video/                # 视频模块
        ├── decoder.c/.h      # 样本读取/NAL 展开与 Video M2M 解码
        ├── display.c/.h      # 面板适配与 direct/wb 显示
        ├── presenter.c/.h    # 写回/显示任务的异步提交与确认
        └── picture.h         # 解码画面与显示租约结构
```

音频模块按“源流生产—PCM ring—codec 输出/时钟”分层；视频模块按解码、显示和
呈现栅栏分层；`player.c` 只负责串联播放会话与音画时钟。公共的 MP4 读取、
编辑列表呈现时间换算、AVC 样本 NAL 长度归一化、文件缓冲位于
[common/video](../../common/video)。卷管理和 USB 主机、设备支持位于
[common/media](../../common/media)。AAC 解码器和 MP4 解封装库分别位于
`zephyr-components/libs/media/aac` 与 `zephyr-components/libs/media/mp4`。

## 构建

默认从 FAT16/FAT32 的 TF 卡读取，需要 MP4 解封装库、AAC 解码库、内部
codec 音频驱动和 Suniv Video M2M 驱动。Nano 使用 480×272 RGB666 面板，
R3 使用 480×272 RGB565 面板，Reel 使用板载面板。

```sh
west build -p always -b lichee_nano/f1c100s -d build/video-app-nano \
    zephyr-suniv-examples/applications/video
```

切换到带卡槽的 Reel 或 R3 时将板型换为 `evlers_reel/f1c100s` 或
`mangopi_r3/f1c200s`，分别使用独立构建目录。R3 overlay 打开 `&codec` 节点；
Reel 的板级 devicetree 已使能内部 codec 和扬声器功放，无需额外 overlay。
Nano 的 devicetree 未使能内部 codec，构建后自动只播放视频轨道，忽略 AAC
音轨。

Reel 使用 U 盘时，选择 USB Host 配置。通过电池供电，让板上 OTG 升压电路
为 U 盘提供 VBUS。不要同时在 Type-C 口接外部 VBUS。使用独立串口控制。
Reel 启动后先拔掉电脑数据线，执行 `usb on`，接入 OTG 转接头和 U 盘。
等到 `/USB: mounted` 后再播放。用 `usb` 查看升压、Host、MSC 和挂载状态。

```sh
west build -p always -b evlers_reel/f1c100s -d build/video-app-reel-usb \
    zephyr-suniv-examples/applications/video -- \
    -DEXTRA_CONF_FILE=usb_host.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/evlers_reel_usb_host.overlay
```

R3 自动启动 Host，使用 `boards/mangopi_r3_usb_host.overlay`，需为板子和
U 盘提供合适的 5 V 电源。U 盘支持 FAT16/FAT32/exFAT，逻辑扇区 512 字节。
选择 USB Host 角色时，`/SD:` 与 `/USB:` 卷都以只读标志
常驻挂载，`fs` 写操作返回 `-EROFS`。`CONFIG_FILE_SYSTEM_SHELL=y` 提供 `fs`
命令浏览卷，后台线程在拔卡或更换 U 盘后自动卸载旧挂载并重新挂载。

默认构建（未选择 USB Host）中 `/SD:` 以读写方式常驻挂载。需要从电脑传文件到
TF 卡时选择 USB MSC Device 配置（与 USB Host 二选一）：

```sh
# MangoPi R3
west build -p always -b mangopi_r3/f1c200s -d build/video-app-r3-usbmsc \
    zephyr-suniv-examples/applications/video -- \
    -DEXTRA_CONF_FILE=usb_msc.conf \
    -DEXTRA_DTC_OVERLAY_FILE=boards/mangopi_r3_usb_device.overlay

# Evlers Reel：板型换为 evlers_reel/f1c100s，overlay 换为
# boards/evlers_reel_usb_device.overlay。
```

需要从电脑传文件时先在串口执行 `usb_msc on` 开启共享，电脑出现一个可移动
磁盘（LUN0，对应 TF 卡 `/SD:`）。复制 MP4 后安全弹出/卸载，再执行
`usb_msc off` 停止共享并将 `/SD:` 重新挂载回板端，随后用 `fs ls /SD:` 确认
文件并 `video play /SD:/clip.mp4`。USB MSC 设备模式共享期间（电脑作为 USB
Host 已配置设备时），本地卷处于导出状态，`video play` 返回 `-EBUSY`；
`usb_msc status` 查看状态，`usb_msc on` / `usb_msc off` 切换共享。执行 `fs`
shell 命令期间，后台线程会暂缓自动卸载或导出，命令结束后再继续。切换 USB
角色需要重新构建。

## Reel 竖屏片源

以下命令使用带 libx264 的 FFmpeg，将方形像素的逐行视频等比缩放到
480×800 并居中补黑边。使用原生 60 fps 素材评估运动流畅度。
低帧率片源经 `fps=60` 补帧后会出现重复画面。实际显示帧率受面板刷新率、
解码耗时和存储带宽限制。

```sh
ffmpeg -n -i input.mp4 -map 0:v:0 -map 0:a:0? \
    -vf "scale=480:800:force_original_aspect_ratio=decrease:force_divisible_by=2,pad=480:800:(ow-iw)/2:(oh-ih)/2,setsar=1,fps=60" \
    -c:v libx264 -preset veryfast -profile:v main -level:v 3.2 -pix_fmt yuv420p -crf 26 \
    -c:a aac -ar 48000 -ac 2 -b:a 128k \
    -x264-params "bframes=1:b-pyramid=none:b-adapt=0:ref=1:aud=1:keyint=60:scenecut=0:slices=50:sliced-threads=0:weightp=0:weightb=0" \
    -movflags +faststart reel.mp4
```

`slices=50` 对应 800 行画面中的 50 个宏块行；调整高度时按
`ceil(高度 / 16)` 重新计算。横屏旋转方法和色度兼容说明见
[驱动示例的片源制作说明](../../drivers/video/README.md)。

## 用法

在 Shell 中执行 `video -h` 查看播放命令。应用使用 `video` 作为根命令，
请保持 Zephyr 的 `CONFIG_VIDEO_SHELL` 关闭，避免与同名驱动命令冲突。
[VE 驱动示例](../../drivers/video/README.md) 单独构建，使用 `ve_mp4` 等命令。

```text
video play /SD:/clip.mp4
video status
video pause
video seek 2000
video resume
video stop
video play /SD:/clip.mp4 2000
```

- `play` 异步启动。可选位置和 `seek` 的单位均为毫秒。定位先按编辑列表把
  影片呈现时间换算为轨道时间戳，再选择不晚于该时间戳的同步样本，从那里重新
  播放。音频以重排后的首个可见画面为基准，定位时先解码前一个 AAC 访问单元
  恢复重叠数据。若请求落在视频起始空白段内，则从请求位置运行时间轴，直到
  第一帧到时才上屏。编辑范围外的画面不会上屏。含 B 帧时同步帧的
  实际呈现时间可能与请求时间有少量偏移。暂停时请求定位，恢复后生效。播放中
  再次启动返回 `-EBUSY`。停止后等 `video status` 显示 `idle` 再打开文件。
- 暂停时先让已提交的音频 DMA 块播完，再以约 1 ms 淡出切到静音块继续供给
  codec DMA，不关闭 DAC 或重配音频通道；恢复时在块边界淡入并从 PCM ring
  继续播放，暂停期间媒体时钟不前进。视频正常结束时若音频尚未播完，会保持
  最后一帧直到音频播完，再返回 `state=idle result=0`。
- USB Host 构建用 `usb on` 启动，`usb` 或 `usb status` 查询状态，
  `video play /USB:/clip.mp4` 播放。先执行 `video stop`，再用 `usb off`
  卸载 U 盘并停止 Host。U 盘占用时返回 `-EBUSY`。Reel 会释放升压，接回电脑前
  确认 `otg=off`。R3 的直供 VBUS 保持通电。
- `fs ls /` 列出卷，`fs ls /SD:` 或 `fs ls /USB:` 浏览文件，`fs cat`
  读取文件；默认/设备构建的 `/SD:` 可读写，USB Host 构建的 `/SD:` 与 `/USB:`
  为只读挂载，写入、创建和删除返回 `-EROFS`。
- USB MSC 设备构建提供 `usb_msc on | off | status` 控制共享与本地重新挂载。
- `video status` 显示状态、返回值、已显示帧数、总样本数、定位起点 `first`、尺寸、
  显示路径和统计。正常播完为 `state=idle result=0`，主动停止通常返回
  `-ECANCELED`。`position_ms` 和 `duration_ms` 使用应用编辑列表后的影片呈现
  时间。`discarded` 在同一播放任务内累计 IDR 处被丢弃的待显示帧；定位会重新
  打开解码流，但此前已显示和丢弃的计数仍保留。未定位且正常播完时
  `frames + discarded + clipped + late_dropped` 应等于 `samples`。其中
  `clipped` 统计编辑范围外的画面，`late_dropped` 统计因落后音频而跳过的画面。
  `frames`、`fps`、`max_interval_us`、
  `fence_us` 和各阶段平均耗时用于分析播放与显示性能；各统计不可直接相加
  估算帧率。
- 播放 AAC 音轨时额外输出一行 `audio=...`：采样率、声道数、已解码 AAC 帧数、
  已完成的有效 PCM 块数、欠载补静音块数 `underruns`、平均每帧解码耗时 `decode_us` 和
  锁存的 `error`。`av_sync` 按显示生效的 VSYNC 时刻计算平均和最大绝对误差。
  `audio_minus_video_us` 为音频时间减画面目标时间的均值，正数表示画面落后。
  `video_ahead_us` 和 `video_behind_us` 分别是画面最大超前和落后量。
  这些数据反映 DMA 与显示时序，不能直接体现扬声器和面板的物理延迟。
- `CONFIG_AUDIO_CODEC_SHELL=y` 可在播放中通过 shell 调节内部 codec，无需停止
  播放（设备名可用 `device list` 确认）：

```text
codec set_prop codec@1c23c00 volume all 30
codec set_prop codec@1c23c00 volume all 80
codec set_prop codec@1c23c00 mute all 1
codec set_prop codec@1c23c00 mute all 0
```

- 只改容器不能消除色度预测偏差；对梯度较大的受控素材，建议按宏块行切片，
  参见[驱动示例的片源制作说明](../../drivers/video/README.md)。

## 支持范围与限制

- 容器与解封装：经典非分片、未加密 MP4；最多 4 条轨道、8 个 `mdat` 区间，
  每条轨道单组 sample description。拒绝 `moof`/`mvex` 分片、`stz2` 紧凑样本表、
  `encv`/`enca` 加密条目。支持单段简单 `edts/elst` 编辑列表（累计空编辑延迟、
  单个非空编辑、速率 1.0）；多段非空编辑或非单位速率返回 `-ENOTSUP`。编辑
  列表用于把原始 PTS 映射到影片呈现时间，并用于音轨起点对齐；不应用 `tkhd`
  旋转矩阵，旋转过的片源需先转码为正向画面。
- 视频码流：只选择第一条 `avc1` 轨道，解码器支持逐行 8 位 4:2:0 的 Baseline、
  Main 和 High 子集；隔行、自定义缩放矩阵等不接受（完整范围见
  [zephyr-suniv 的驱动说明](https://github.com/Evlers/zephyr-suniv/blob/main/doc/video/README.zh-CN.md)）。
  只取 avcC 中第一组 SPS/PPS，出现第二组返回 `-ENOTSUP`；NAL 长度支持 1、2、
  4 字节，3 字节拒绝。可见尺寸不超过 1920×1088 且宽高为偶数；每个访问单元至少
  含一个类型 1 或 5 的切片 NAL。HEVC、AV1、VP9 和 MPEG-4 Part 2 均不支持。
- 音频码流：只选择第一条 `mp4a`/AAC 轨道，解码 MP4 原始 AAC-LC 访问单元
  （AudioSpecificConfig，AOT 2，1024 样本/帧，单声道或立体声）。支持采样率
  8k / 11.025k / 12k / 16k / 22.05k / 24k / 32k / 44.1k / 48k / 88.2k / 96k；
  不做重采样，须同时被 AAC 解码器和内部 codec DAC 支持（7350/64000 Hz 由
  codec DAC 拒绝，176.4k/192k 超出 AAC-LC 解码器范围）。HE-AAC/SBR/PS、
  AAC-Main、5.1 等多声道及 7.35k/64k 等不支持的配置返回错误。内部 codec
  默认输出 16-bit PCM。板子没有可用内部 codec 时忽略音轨，退回纯视频时钟播放。
- `CONFIG_PLAYER_PCM_S16` 保持 AAC 原有 PCM16 直通路径。选择
  `CONFIG_PLAYER_PCM_S24` 或 `CONFIG_PLAYER_PCM_S32` 时，AAC 以紧凑 24 位输出，
  转换为高位对齐的 32 位字。输出设备须支持所选格式和 DMA 回调，当前内部
  codec 只接受 16 位。音频时钟按有效采样帧计时，不计末块填充。
  每块 1024 帧，双声道下宽格式每块 8 KiB，16 位每块 4 KiB。
  暂停和恢复使用 `CONFIG_PCM_GAIN` 的线性淡出和淡入。
  字幕和其他附加轨道忽略，MJPEG/JPEG 播放不在本示例内。
- 音画同步使用独立音频线程和 64 KiB Zephyr 环形缓冲。编辑边界、起始静音和
  尾帧按绝对采样位置计算。开始播放或定位时先填满缓冲（双声道 16 块、单声道
  32 块），较短的音轨预解码至结尾。这样能减少首帧后的 CPU 争用，启动和定位
  需等待这段预解码。DMA 完成回调通过消息队列通知工作项补充两个输出槽。
  暂停或欠载时以淡出静音维持 DAC 工作，媒体时钟冻结，数据恢复后淡入。
  影片本身的静音段计入播放时间，最后一个块的填充部分不计入。
- 视频以音频为主时钟对齐 VSYNC。画面落后超过 `CONFIG_VIDEO_PLAYER_LATE_MS`
  （默认 50 ms）时，仍解码并保留参考帧，只跳过该次显示。设为 0 可关闭追帧。
  写回路径会利用等帧时间把画面转换到空闲的 RGB 缓冲，等到目标刷新周期再换帧。
  音频先结束时用系统时钟播放视频尾段。DMA 传输或重启失败返回 `-EIO`，
  超过四个块周期加 100 ms 无完成通知返回 `-ETIMEDOUT`，可在空闲后重新播放。
- 单帧压缩数据及展开为 4 字节 NAL 长度后的数据均不得超过
  `CONFIG_VIDEO_MP4_SAMPLE_KIB`；超限或畸形样本终止本次播放。AAC 访问单元
  上限为 8 KiB，超限同样终止播放。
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
- 默认启用 `CONFIG_AUDIO`、`CONFIG_AUDIO_CODEC`、`CONFIG_AUDIO_CODEC_SHELL`
  和 `CONFIG_AAC_DECODER`；有内部 codec 节点的板子同时启用 `CONFIG_CODEC_SUNIV`。
  音频路径使用固定内存：AAC 解码器状态与临时缓冲约 39 KiB、64 KiB PCM ring、
  24 KiB 音频解封装工作区、约 28 KiB 读写/待发缓冲，以及 8 KiB 音频工作线程栈。
- `CONFIG_SYS_CLOCK_TICKS_PER_SEC=1000` 提供 1 ms 调度粒度，用于把视频提交
  安排在目标 VSYNC 之前；降低 tick 频率会增大同步抖动。
- 视频读取线程和音频解码线程会同时读同一 FAT 卷，因此启用
  `CONFIG_FS_FATFS_LFN_MODE_STACK=y` 和 `CONFIG_FS_FATFS_REENTRANT=y`；
  LFN 工作缓冲放在调用栈上，FatFs 为每个卷提供互斥锁。
- `CONFIG_FS_FATFS_READ_ONLY=y` 不是本示例的必需配置：播放器只用 `FS_O_READ`
  打开文件，不执行写入或创建；`/SD:` 默认需要支持 `fs` shell 和 USB MSC
  写入，USB Host 构建通过挂载只读标志限制本地写入。需要底层 FatFs 也裁剪
  写路径时可在该模块自身修复并启用。
