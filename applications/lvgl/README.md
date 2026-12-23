# lvgl

suniv 三块板上的 LVGL v9 官方 demo：

| 板卡 | 面板 | framebuffer | 触摸 | 背光 |
|---|---|---|---|---|
| Evlers Reel（F1C100s） | 480x800 RGB565 | RGB565（16 bpp） | GT911 | PWM（PE6） |
| MangoPi R3（F1C200s） | 480x272 RGB565 | RGB565（16 bpp） | GT911 | 硬件常亮，无 PWM |
| Lichee Nano（F1C100s） | 480x272 RGB666 | RGB888（24 bpp） | 未配置 | 无 PWM / GPIO 控制 |

demo 通过 Kconfig 在构建时选择（默认 widgets），每个镜像只运行一个官方
demo；LVGL 的 CPU/FPS 监测层和自带 shell 同时启用。面板时序、framebuffer
格式、触摸和背光差异由 `boards/<board>_<soc>.overlay` 和
`boards/<board>_<soc>.conf` 选择，应用代码从 `zephyr,display` 节点推导分辨率
和像素格式。

## 构建

默认构建就是 DIRECT 直扫 + 双缓冲：`prj.conf` 打开
`LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB` 和 `LV_Z_DOUBLE_VDB`，板级 `.conf` 选择与
devicetree `framebuffer-format` 一致的 LVGL 颜色格式（Reel/R3 为 RGB565，
Nano 为 RGB888）。

```sh
# Evlers Reel：默认 widgets demo（480x800 RGB565，GT911 触摸）
west build -p always -b evlers_reel/f1c100s \
    -d build/lvgl \
    zephyr-suniv-examples/applications/lvgl

# MangoPi R3：默认 widgets demo（480x272 RGB565，GT911 触摸）
west build -p always -b mangopi_r3/f1c200s \
    -d build/lvgl-r3 \
    zephyr-suniv-examples/applications/lvgl

# Lichee Nano（480x272 RGB666 面板，RGB888 framebuffer，无触摸）
west build -p always -b lichee_nano/f1c100s \
    -d build/lvgl-nano \
    zephyr-suniv-examples/applications/lvgl

# 选择其它 demo（LV_Z_DEMO choice）
west build -p always -b evlers_reel/f1c100s \
    -d build/lvgl \
    zephyr-suniv-examples/applications/lvgl -- \
    -DCONFIG_LV_Z_DEMO_BENCHMARK=y
```

ARGB8888 变体（仅 Evlers Reel）：应用
`boards/evlers_reel_argb8888.overlay` 把 framebuffer 改回 32 位，并关闭
DIRECT 直扫，回到模块默认的 partial refresh：

```sh
west build -p always -b evlers_reel/f1c100s \
    -d build/lvgl-argb \
    zephyr-suniv-examples/applications/lvgl -- \
    -DEXTRA_DTC_OVERLAY_FILE=boards/evlers_reel_argb8888.overlay \
    -DCONFIG_LV_COLOR_FORMAT_RGB565=n \
    -DCONFIG_LV_COLOR_FORMAT_ARGB8888=y \
    -DCONFIG_LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB=n \
    -DCONFIG_LV_Z_FLUSH_THREAD=y \
    -DCONFIG_LV_Z_VDB_SIZE=10 \
    -DCONFIG_LV_Z_VDB_ALIGN=4
```

可选的 `LV_Z_DEMO`：`LV_Z_DEMO_WIDGETS`（默认）、`LV_Z_DEMO_BENCHMARK`、
`LV_Z_DEMO_MUSIC`、`LV_Z_DEMO_KEYPAD_AND_ENCODER`。

## 显示性能配置

显示驱动提供内部帧缓冲、性能开关和一个 DMA 批大小配置：

| Kconfig | 默认 | 作用 |
|---|---|---|
| `CONFIG_DISPLAY_SUNIV_INTERNAL_FB` | y | 驱动保留内部 framebuffer 给 `display_write()`/`clear()`/`read()`；默认再开 `DOUBLE_BUFFER`（两块、VSYNC 交换、无撕裂）。LVGL 直扫配置设为 n，帧缓冲全部由应用 `.bss` 提供，驱动只接收指针 |
| `CONFIG_DISPLAY_SUNIV_DOUBLE_BUFFER` | y | `INTERNAL_FB` 下保留两块内部 framebuffer：提交等 VSYNC、切换扫描地址，并把上一帧脏区从 front 同步到 back；关闭则单缓冲、延迟更低但可能撕裂 |
| `CONFIG_DISPLAY_SUNIV_DIRTY_SYNC` | y | 内部 fb 路径只 cache-flush 本帧写过的区域，否则整帧 flush；脏区跟踪本身在双缓冲时始终开启 |
| `CONFIG_DISPLAY_SUNIV_DMA_ROW_COPY` | y | 内部 fb 路径的部分宽度矩形用 DMA block list（每行一个 block），关闭则 CPU memcpy |
| `CONFIG_DMA_SUNIV_MAX_BLOCKS` | 16 | 一次 DMA 最多提交的 block 数，即多行拷贝每批的行数 |

**脏区同步**：驱动把一帧内 `display_write()` 写过的矩形并成一个包围盒，提交前
只 cache-flush 该区域；`DISPLAY_SUNIV_INTERNAL_FB=n` 时这三条阻塞 API 返回
`-ENOTSUP`，由应用通过 `suniv_display_present_fb()` 直接提交自己的缓冲。

**DMA 策略**：整行宽且 ≥4 KiB 用一次连续 DMA；部分宽度但 ≥4 KiB 用多行 DMA；
更小或不对齐的回退 memcpy。DMA 只服务内部 fb 路径。

**应用帧缓冲**：`LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB` 按 `zephyr,display` 节点的
`width`/`height`/`framebuffer-format` 计算尺寸和每像素字节数，在应用 `.bss`
里放两块 32 字节对齐的静态帧缓冲（三缓冲选项再加一块），用
`lv_display_set_buffers()`/`lv_display_set_3rd_draw_buffer()` 交给 LVGL；驱动
只接收当前提交的帧地址。每块大小：Reel 480x800x2 = 768,000 B，R3
480x272x2 = 261,120 B，Nano 480x272x3 = 391,680 B。双缓冲与三缓冲共用同一套
提交和同步接口（同步拷贝按实际 bpp 计算行字节和偏移）。DEBE 一次只能等待
一个新地址生效。复用上一块扫描缓冲之前，应用通过
`suniv_display_wait_presented()` 确认切换完成。

应用默认配置：DIRECT 直扫 + 双缓冲（`LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB`
+ `LV_Z_DOUBLE_VDB`，应用 `.bss` 两块板级格式的 framebuffer，VSYNC fence）、
`LV_DEF_REFR_PERIOD=8`、`LV_USE_CHECK_ARG=n`、
`LV_DRAW_LAYER_SIMPLE_BUF_SIZE=76800`、`LV_Z_RUN_LVGL_ON_WORKQUEUE=y`
（`main()` 不再运行 LVGL 循环，应用侧创建 UI 要持 `lvgl_lock()`）。
`prj.conf` 还启用 `CONFIG_SPEED_OPTIMIZATIONS=y`（-O2，widgets 场景渲染
23→19 ms）。触摸板（Evlers Reel）的板级配置另启用
`CONFIG_INPUT_THREAD_PRIORITY_OVERRIDE=y`（输入线程优先级 1，避免渲染把
触摸坐标分发推迟到下一帧）。

### benchmark

```sh
west build -p always -b evlers_reel/f1c100s \
    -d build/lvgl-benchmark \
    zephyr-suniv-examples/applications/lvgl -- \
    -DCONFIG_LV_Z_DEMO_BENCHMARK=y \
    -DCONFIG_LV_Z_SUNIV_DIRECT_TIMING=y

xfel ddr
xfel write 0x80000000 build/lvgl-benchmark/zephyr/zephyr.bin
xfel exec 0x80000000
```

其它板卡把 `-b` 和 `-d` 换成对应板卡即可（例如
`-b mangopi_r3/f1c200s -d build/lvgl-benchmark-r3`）。

16 个场景约 70 s，结束时通过 `LV_LOG` 输出 CSV（`Name, Avg. CPU, Avg. FPS,
Avg. time, render time, flush time`）。再加
`-DCONFIG_LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB3=y` 得到三缓冲版本（第三块
framebuffer 由应用 `.bss` 提供）。直扫路径下三块缓冲都通过
`suniv_display_present_fb()` 提交。DEBE 同时只有一个待锁存地址，LVGL
在同步另外两块缓冲之前等待该地址生效。提交或等待失败时，保留脏区并安排
整帧重试。主动消隐时等待恢复显示，第三块缓冲初始化失败会终止挂接。

### 性能数据

以下为 Evlers Reel 480x800 RGB565、LVGL benchmark 16 个场景的实测（默认
8 ms 刷新周期、1 kHz tick、`-O2`、CPU 720 MHz），单位为 fps：

| 配置 | 全场景平均 | Widgets demo | 滚动容器 | 全屏文字 |
|---|---|---|---|---|
| 双缓冲（默认：EXTFB DIRECT + 双 VDB） | 59 | 31 | 35 | 29 |
| 三缓冲（加 `-DCONFIG_LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB3=y`） | 68 | 47 | 56 | 45 |

- 双缓冲默认配置 RAM 占用约 3.9 MB；三缓冲额外增加一块 768,000 B 的静态
  framebuffer（约 +0.73 MB）。
- 双缓冲 widgets 场景约 19 ms render + 11 ms flush（flush 主要是等待上一块
  缓冲的 VSYNC fence）；三缓冲时 flush 降到约 0 ms，吞吐更高，但触摸滑动
  延迟略大于双缓冲（多出一帧排队），所以默认选双缓冲。
- 重负载场景（widgets、全屏文字等）受软件渲染 ~19–22 ms 的限制在 29–31
  fps 左右；轻负载场景受 58–60 Hz 面板刷新限制。
- ARGB8888 变体需关闭 EXTFB 直扫并改用模块默认 flush 路径，只用于格式/overlay
  对比，性能明显低于 RGB565 默认配置。

## 命令

```text
lvgl stats           # LVGL 统计
lvgl stats memory    # LVGL heap 使用情况
lvgl_plane on|off    # LAYER1/2 半透明状态栏叠加
fel                  # 返回 bootloader FEL
```

Reel 和 R3 上用触摸操作；Nano 当前没有配置触摸设备，demo 仅显示。屏幕上
同时显示 CPU/FPS 浮层。

## LAYER1/2 overlay

`lvgl_plane on|off` 通过 `suniv_display_plane_configure()` 在 LVGL 的 LAYER0
之上叠加两条 ARGB8888 半透明黑色状态栏（宽度取面板宽度）：

- LAYER1：宽 x100，y = 面板高度 - 100（Reel：480x100，y=700），A=0xa0，
  顶部 2 像素不透明白边，priority 1；
- LAYER2：宽 x60，y=0，A=0xc0，底部 2 像素不透明白边，priority 2。

两条 bar 都使用 pipe 1、互不重叠；`lvgl_plane off` 同时关闭。该命令用于在
LVGL UI 上叠加独立硬件状态栏，demo 默认不启用。

## 说明

- 显示：板级 overlay/conf 选择面板时序和 framebuffer 格式：Evlers Reel
  480x800 RGB565（GT911 触摸、PWM 背光）、MangoPi R3 480x272 RGB565
  （GT911 触摸、背光硬件常亮）、Lichee Nano 480x272 RGB666 面板 + RGB888
  framebuffer（无 PWM / 无触摸）。`src/lv_port_disp.c` 从 `zephyr,display`
  节点推导直扫池的分辨率、stride 和 bpp，并支持 RGB565/RGB888/ARGB8888；
  LVGL 通过 `zephyr,display` 自动创建显示设备，flush 走 Zephyr Display API，
  由 workqueue 驱动。
- 触摸：Evlers Reel 和 MangoPi R3 的 GT911 通过 Zephyr Input API 产生事件，
  LVGL 通过 `zephyr,touch` chosen 自动创建 pointer 输入设备。R3 的 GT911 在
  `boards/mangopi_r3_f1c200s.overlay` 中挂在共享 TWI0（PD0/PD12）上：地址
  `0x5D`，`irq-gpios` = PE12，`reset-gpios` = PA0（由触摸驱动自行复位和
  选地址）；R3 板载的 NS2009 电阻触摸本示例不使用。Nano 上没有配置触摸。
  `src/gt911_strap.c` / `src/gt911_config.c` 仅在 devicetree 存在
  `goodix,gt911` 节点时编译。
- 监测：`LV_USE_SYSMON`、`LV_USE_PERF_MONITOR` 已启用，屏幕上显示 CPU/FPS
  浮层；LVGL 自带 shell 同时启用，用 `lvgl stats` / `lvgl stats memory`
  查看内存。屏幕上的内存浮层需要 LVGL builtin allocator，Zephyr 移植层用
  自己的 sys_heap，所以内存走 shell 查看。
- 官方 demo 不是可重入的：它们会创建无法通过公开 API 停止的内部定时器，
  因此每个镜像只编入并启动一个 demo，不做运行期切换。
- 以下 GT911 细节仅适用于配置了 GT911 的 Evlers Reel：
- GT911 地址：复位上升沿 INT 高选 `0x14`、低选 `0x5D`。本面板在 `0x14`
  下配置块读回全零且控制器不扫描，必须使用 `0x5D`。
- GT911 报点率：配置块 `0x8056` 是 `Refresh_Rate`，报点周期为 `5+N` ms。
  `src/gt911_config.c` 在触摸驱动初始化后读出整块配置、只改这个字节（板级
  配置 `CONFIG_LV_Z_SUNIV_GT911_REFRESH_RATE=5`，即控制器的 100 Hz 设置）、
  重算校验和并写回 `0x8100=1` 生效。驱动实际看到的周期约为配置值的 2 倍
  （实测 ~20 ms）；模块出厂 N=15 时约 40 ms。设 0 则完全不改芯片配置。
- 共享复位：PE9 由面板驱动在 `POST_KERNEL` 优先级 90 复位。地址 strap 放在
  `src/gt911_strap.c`：`POST_KERNEL` 优先级 89 的 `SYS_INIT` 把 GT911 INT
  （PE10）拉低，跨过面板复位窗口；触摸驱动在优先级 95 释放该线并探测
  `0x5D`。`89 < 90 < 95` 的顺序是板级集成约束。
- 触摸节点没有 `reset-gpios`，复位线只属于面板驱动；应用只做地址 strap，
  不复位控制器。
