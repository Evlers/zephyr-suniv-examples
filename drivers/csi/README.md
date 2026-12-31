# CSI 摄像头采集与预览

在 MangoPi R3 上通过 8 位 DVP 采集图像，用串口检查帧数据，或在 480×272
RGB565 面板上预览。默认传感器为 OV5640，使用 [R3 板级配置](boards/mangopi_r3_f1c200s.overlay)。
接线见 [R3 硬件说明](https://github.com/Evlers/zephyr-suniv/blob/main/boards/allwinner/mangopi_r3/README.zh-CN.md)。

## 构建

在工作区根目录执行。RGB565 采集和直显可直接使用 Zephyr v4.5.0 的 OV5640 驱动。
需要 YUYV 采集或硬件色彩转换时，先应用 [OV5640 补丁](../../patches/ov5640/README.zh-CN.md)。
该命令会在 Zephyr 仓库中暂存改动。

```sh
# 可选，启用 OV5640 DVP YUYV
python zephyr-suniv-examples/patches/apply.py zephyr --series ov5640

west build -p always -b mangopi_r3/f1c200s -d build/csi \
    zephyr-suniv-examples/drivers/csi
```

## 采集与预览

启动时自动采集 8 帧，报告最后一帧的格式、亮度范围和采样值。默认分辨率为
480×272，也可选择 320×240 或 160×120。

```text
csi_capture rgb565 320 240
csi_preview on
csi_stats
csi_preview off

csi_preview fit
csi_stats
csi_preview off
```

- `on` 按面板分辨率直显 RGB565，传感器必须支持相同尺寸。
- `fit` 保持宽高比，优先用 DEFE 处理 YUYV。若只能采集 RGB565，同尺寸时
  直接显示，缩放时先用 CPU 转为 XRGB8888，临时缓冲需要 `宽 × 高 × 4` 字节。
- 切换模式或单独采集前先执行 `csi_preview off`。用 `csi_stats` 检查帧数
  是否增长，以及 `drops`、`errors` 和显示超时计数是否增加。

### 检查 OV5640 彩条

```text
csi_test_pattern 1
csi_capture rgb565 480 272
csi_capture yuyv 480 272
csi_test_pattern 0
```

未应用补丁时跳过 YUYV 命令。`bar samples` 从左到右取八列，每列显示两个原始
字节。正常彩条依次为白、黄、青、绿、品红、红、蓝、黑。测试图会持续生效，
检查完执行 `csi_test_pattern 0` 恢复摄像头画面。

### 改用 OV2640

将 [OV2640 配置](boards/mangopi_r3_ov2640.overlay) 叠加到 R3 默认配置上。

```sh
west build -p always -b mangopi_r3/f1c200s -d build/csi-ov2640 \
    zephyr-suniv-examples/drivers/csi -- \
    -DEXTRA_DTC_OVERLAY_FILE=boards/mangopi_r3_ov2640.overlay
```

OV2640 的模式表没有 480×272，默认采集和 `on` 会协商失败。使用
`csi_capture rgb565 320 240` 或 `csi_preview fit`。本示例不接收 JPEG。

## 代码入口

- [main.c](src/main.c) 启动采集，[csi_cmds.c](src/csi_cmds.c) 处理串口命令。
- [csi_capture.c](src/csi_capture.c) 演示格式协商、缓冲入队、取帧和释放。
- [csi_preview.c](src/csi_preview.c) 负责预览线程和双缓冲轮换。直显时等待
  VSYNC 锁存后才复用上一帧。停止预览后面板可能仍在扫描最后一帧，因此保留
  两块预览缓冲，并为独立采集预留第三个缓冲槽。
