# lvgl

Evlers Reel（F1C100s）上的 LVGL v9 官方 demo：480x800 RGB565 面板、GT911
电容触摸。demo 通过 Kconfig 在构建时选择（默认 widgets），每个镜像只运行一个
官方 demo；LVGL 的 CPU/FPS 监测层和自带 shell 同时启用。

## 构建

```sh
# 默认 widgets demo
west build -p always -b evlers_reel/f1c100s \
    -d zephyr-suniv-examples/build/lvgl \
    zephyr-suniv-examples/applications/lvgl

# 选择其它 demo（LV_Z_DEMO choice）
west build -p always -b evlers_reel/f1c100s \
    -d zephyr-suniv-examples/build/lvgl \
    zephyr-suniv-examples/applications/lvgl -- \
    -DCONFIG_LV_Z_DEMO_BENCHMARK=y
```

可选的 `LV_Z_DEMO`：`LV_Z_DEMO_WIDGETS`（默认）、`LV_Z_DEMO_BENCHMARK`、
`LV_Z_DEMO_MUSIC`、`LV_Z_DEMO_KEYPAD_AND_ENCODER`。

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

- 显示：480x800，ARGB8888 framebuffer + RGB565 面板总线，DEBE/TCON 扫描；
  面板控制和背光由板级设备完成；LVGL 通过 `zephyr,display` 自动创建显示设备，
  flush 走 Zephyr Display API。
- 触摸：GT911 通过 Zephyr Input API 产生事件，LVGL 通过
  `zephyr,touch` chosen 自动创建 pointer 输入设备。
- 监测：`LV_USE_SYSMON`、`LV_USE_PERF_MONITOR` 已启用，屏幕上显示 CPU/FPS
  浮层；LVGL 自带 shell 同时启用，用 `lvgl stats` / `lvgl stats memory`
  查看内存。屏幕上的内存浮层需要 LVGL builtin allocator，Zephyr 移植层用
  自己的 sys_heap，所以内存走 shell 查看。
- 官方 demo 不是可重入的：它们会创建无法通过公开 API 停止的内部定时器，
  因此每个镜像只编入并启动一个 demo，不做运行期切换。
- GT911 地址：复位上升沿 INT 高选 `0x14`、低选 `0x5D`。本面板在 `0x14`
  下配置块读回全零且控制器不扫描，必须使用 `0x5D`。
- 共享复位：PE9 由面板驱动在 `POST_KERNEL` 优先级 90 复位。地址 strap 放在
  `src/gt911_strap.c`：`POST_KERNEL` 优先级 89 的 `SYS_INIT` 把 GT911 INT
  （PE10）拉低，跨过面板复位窗口；触摸驱动在优先级 95 释放该线并探测
  `0x5D`。`89 < 90 < 95` 的顺序是板级集成约束。
- 触摸节点没有 `reset-gpios`，复位线只属于面板驱动；应用只做地址 strap，
  不复位控制器。
