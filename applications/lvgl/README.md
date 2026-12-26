# lvgl — LVGL v9 官方 demo

默认运行 Widgets，使用 DIRECT 双缓冲。每个镜像只运行一个 demo，切换时需重新构建。

| 板卡 | 面板 | framebuffer | 触摸 | 背光 |
|---|---|---|---|---|
| Evlers Reel（F1C100s） | 480x800 RGB565 | RGB565（16 bpp） | GT911 | PWM（PE6） |
| MangoPi R3（F1C200s） | 480x272 RGB565 | RGB565（16 bpp） | GT911 | 硬件常亮，无 PWM |
| Lichee Nano（F1C100s） | 480x272 RGB666 | RGB888（24 bpp） | 未配置 | 无 PWM / GPIO 控制 |

## 代码结构

- [CMakeLists.txt](CMakeLists.txt) 按配置编入 LVGL 自带的 demo，[main.c](src/main.c) 启动所选 demo。
- [lv_port_disp.c](src/lv_port_disp.c) 对接帧缓冲和显示刷新，[plane_overlay.c](src/plane_overlay.c) 演示独立硬件图层。
- [gt911_strap.c](src/gt911_strap.c) 在复位时选择触摸地址，[gt911_config.c](src/gt911_config.c) 调整报点配置。

## 构建

```sh
# Evlers Reel
west build -p always -b evlers_reel/f1c100s \
    -d build/lvgl \
    zephyr-suniv-examples/applications/lvgl

# MangoPi R3
west build -p always -b mangopi_r3/f1c200s \
    -d build/lvgl-r3 \
    zephyr-suniv-examples/applications/lvgl

# Lichee Nano
west build -p always -b lichee_nano/f1c100s \
    -d build/lvgl-nano \
    zephyr-suniv-examples/applications/lvgl
```

选择其它 demo 时，在构建命令末尾追加 `--` 和对应选项。

| Demo | 选项 |
|---|---|
| Widgets | `-DCONFIG_LV_Z_DEMO_WIDGETS=y` |
| Benchmark | `-DCONFIG_LV_Z_DEMO_BENCHMARK=y` |
| Music | `-DCONFIG_LV_Z_DEMO_MUSIC=y` |
| Keypad and Encoder | `-DCONFIG_LV_Z_DEMO_KEYPAD_AND_ENCODER=y` |

## 运行

屏幕显示 CPU 和 FPS。内存使用情况通过串口查看。

```text
lvgl stats           # LVGL 统计
lvgl stats memory    # LVGL heap 使用情况
lvgl_plane on|off    # LAYER1/2 半透明状态栏叠加
```

`lvgl_plane on` 在界面顶部和底部叠加半透明硬件图层，`lvgl_plane off` 同时关闭两层。

## 显示配置

- 直扫要求 LVGL 颜色格式与设备树的 `framebuffer-format` 一致。开启
  `CONFIG_LV_Z_SUNIV_DIRECT_SCANOUT_EXTFB3=y` 可使用三缓冲，额外占用一整帧内存，
  也可能增加触摸到画面更新的延迟。
- Benchmark 可加 `-DCONFIG_LV_Z_SUNIV_DIRECT_TIMING=y` 查看渲染和刷新耗时。
  LVGL 统计的 FPS 可能高于实际面板刷新率。
- LVGL 运行在工作队列中。应用线程创建或修改控件时需用 `lvgl_lock()` 和 `lvgl_unlock()` 保护。

### Reel 使用 ARGB8888

以下配置同时修改帧缓冲格式，并将 DIRECT 直扫切换为局部刷新。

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

## 触摸接线

- Reel 的 GT911 与面板共用 PE9 复位线。复位期间 PE10（INT）必须拉低以选择 `0x5D`。
  保留 `src/gt911_strap.c`、面板复位、触摸探测的初始化顺序（89、90、95）。
  不要再给触摸节点配置 `reset-gpios`。`CONFIG_LV_Z_SUNIV_GT911_REFRESH_RATE=0` 保留控制器原有报点设置。
- R3 的 GT911 使用 TWI0（PD0/PD12），地址 `0x5D`，中断接 PE12，复位接 PA0。
  本例不使用板载 NS2009。
