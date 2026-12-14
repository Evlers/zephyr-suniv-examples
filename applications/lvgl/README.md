# lvgl

Evlers Reel（F1C100s）上的 LVGL v9 官方 demo：480x800 RGB565 面板、GT911
电容触摸。demo 通过 Kconfig 在构建时选择（默认 widgets），每个镜像只运行一个
官方 demo；LVGL 的 CPU/FPS 监测层和自带 shell 同时启用。

## 构建

默认构建就是 DIRECT 直扫 + 双缓冲 + RGB565（触摸滑动延迟最低）：板级
devicetree 默认 RGB565 framebuffer（与面板总线一致），`prj.conf` 打开
`LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB`、双 VDB 和 RGB565。

```sh
# 默认 widgets demo（DIRECT 双缓冲 RGB565）
west build -p always -b evlers_reel/f1c100s \
    -d build/lvgl \
    zephyr-suniv-examples/applications/lvgl

# 选择其它 demo（LV_Z_DEMO choice）
west build -p always -b evlers_reel/f1c100s \
    -d build/lvgl \
    zephyr-suniv-examples/applications/lvgl -- \
    -DCONFIG_LV_Z_DEMO_BENCHMARK=y
```

ARGB8888 变体：应用 `boards/evlers_reel_argb8888.overlay` 把 framebuffer
改回 32 位，并关闭 DIRECT 直扫（直扫池是 RGB565），回到模块默认的 partial
refresh：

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

**应用帧缓冲**：`LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB` 在应用 `.bss` 里放两块
480x800 RGB565、32 字节对齐的静态帧缓冲（三缓冲选项再加一块），用
`lv_display_set_buffers()`/`lv_display_set_3rd_draw_buffer()` 交给 LVGL；驱动
不分配、不校验这些指针。三缓冲需调用
`suniv_display_set_present_buffers(dev, 3)` 告知驱动 fence 宽度。

触摸驱动 UI 推荐**双缓冲**：三缓冲允许渲染提前排到下一帧，但会多一帧
排队延迟，滑动起步时能感觉到跳帧；双缓冲需要等 fence 后才能复用缓冲，
帧率略低但跟手更好。三缓冲只用于需要最大吞吐的 benchmark。

应用默认配置：DIRECT 直扫 + 双缓冲（`LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB`
+ `LV_Z_DOUBLE_VDB`，应用 `.bss` 两块 RGB565 framebuffer，VSYNC fence）、
`LV_DEF_REFR_PERIOD=8`、`LV_USE_CHECK_ARG=n`、
`LV_DRAW_LAYER_SIMPLE_BUF_SIZE=76800`、`LV_Z_RUN_LVGL_ON_WORKQUEUE=y`
（`main()` 不再运行 LVGL 循环，应用侧创建 UI 要持 `lvgl_lock()`）。
`prj.conf` 还启用 `CONFIG_SPEED_OPTIMIZATIONS=y`（-O2，widgets 场景渲染
23→19 ms）和 `CONFIG_INPUT_THREAD_PRIORITY_OVERRIDE=y`（输入线程优先级 1，
避免渲染把触摸坐标分发推迟到下一帧）。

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

16 个场景约 70 s，结束时通过 `LV_LOG` 输出 CSV（`Name, Avg. CPU, Avg. FPS,
Avg. time, render time, flush time`）。再加
`-DCONFIG_LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB3=y` 得到三缓冲版本（第三块
framebuffer 由应用 `.bss` 提供）。直扫路径下三块缓冲都通过
`suniv_display_present_fb()` 提交，驱动不保存 framebuffer。

### 性能数据

480x800、16 ms 刷新，fps / CPU / 平均帧时间：

| 配置 | 全场景平均 | Widgets demo | 滚动容器 | 全屏文字 |
|---|---|---|---|---|
| ARGB8888 单缓冲 | 14 / 39% / 95 ms | 6 | 6 | 5 |
| ARGB8888 双缓冲 | 8 / 26% / 150 ms | 4 | 4 | 3 |
| RGB565 单缓冲 | 21 / 28% / 51 ms | 12 | 12 | 9 |
| RGB565 单缓冲 + 双 VDB + flush 线程 | 23 / 39% / 43 ms | 13 | 13 | 12 |
| RGB565 双缓冲 | 15 / 27% / 72 ms | 8 | 9 | 6 |
| RGB565 双缓冲 + 双 VDB + flush 线程 | 17 / 36% / 61 ms | 10 | 9 | 8 |

RAM：RGB565 单缓冲约 3.1 MB，双缓冲约 4.0 MB。推荐：需要最快（可接受撕裂）
用 RGB565 单缓冲 + 双 VDB + flush 线程；需要完全无撕裂用 RGB565 显示双缓冲 +
双 VDB + flush 线程。

## 命令

```text
lvgl stats           # LVGL 统计
lvgl stats memory    # LVGL heap 使用情况
lvgl_plane on|off    # LAYER1/2 半透明状态栏叠加
fel                  # 返回 bootloader FEL
```

demo 本身用触摸操作；屏幕上同时显示 CPU/FPS 浮层。

## LAYER1/2 overlay

`lvgl_plane on|off` 通过 `suniv_display_plane_configure()` 在 LVGL 的 LAYER0
之上叠加两条 ARGB8888 半透明黑色状态栏：

- LAYER1：480x100，y=700，A=0xa0，顶部 2 像素不透明白边，priority 1；
- LAYER2：480x60，y=0，A=0xc0，底部 2 像素不透明白边，priority 2。

两条 bar 都使用 pipe 1、互不重叠；`lvgl_plane off` 同时关闭。该命令用于在
LVGL UI 上叠加独立硬件状态栏，demo 默认不启用。

## 说明

- 显示：板级默认 480x800 RGB565 framebuffer（与 RGB565 面板总线一致），
  DEBE/TCON 扫描；ARGB8888 通过 `boards/evlers_reel_argb8888.overlay`
  切换。面板控制和背光由板级设备完成；LVGL 通过 `zephyr,display`
  自动创建显示设备，flush 走 Zephyr Display API，由 workqueue 驱动。
- 触摸：GT911 通过 Zephyr Input API 产生事件，LVGL 通过
  `zephyr,touch` chosen 自动创建 pointer 输入设备。
- 看门狗：bootloader 在跳转前武装 wdt0（16 s）。应用链接
  `common/app_watchdog.c`，它在 10 s 超时下由系统 workqueue 喂狗，但只在最近
  3 s 内收到过 `app_watchdog_ping()` 才喂；本 demo 从 LVGL 定时器 ping，所以
  LVGL 卡死会触发复位。
- 监测：`LV_USE_SYSMON`、`LV_USE_PERF_MONITOR` 已启用，屏幕上显示 CPU/FPS
  浮层；LVGL 自带 shell 同时启用，用 `lvgl stats` / `lvgl stats memory`
  查看内存。屏幕上的内存浮层需要 LVGL builtin allocator，Zephyr 移植层用
  自己的 sys_heap，所以内存走 shell 查看。
- 官方 demo 不是可重入的：它们会创建无法通过公开 API 停止的内部定时器，
  因此每个镜像只编入并启动一个 demo，不做运行期切换。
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
