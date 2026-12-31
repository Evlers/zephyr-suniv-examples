# OV5640 DVP YUYV 输出

简体中文 | [English](README.md)

Zephyr v4.5.0 自带的 OV5640 驱动可直接用于 [CSI 示例](../../drivers/csi/README.md)
的 RGB565 采集和直显。需要 YUYV 采集和预览时的硬件色彩转换再应用本补丁。

[补丁](0001-drivers-video-ov5640-add-DVP-YUYV-output.patch) 为 DVP 模式表增加
160×120、320×240 和 480×272 三种 YUYV 格式，并将 YUYV 共用寄存器 `0x4300`
的设置从 `0x3f` 改为 `0x30`，使字节顺序为 `Y0 U0 Y1 V0`。此设置也会影响
使用同一 Zephyr 驱动的 CSI-2 设备。R3 示例使用并行 DVP 接口。

在工作区根目录执行。应用补丁会暂存 Zephyr 仓库中的改动。
旧工作区已应用同一补丁时，先检查状态，已应用则无需重复操作。

```sh
python zephyr-suniv-examples/patches/apply.py zephyr status --series ov5640
python zephyr-suniv-examples/patches/apply.py zephyr --series ov5640
```

仅撤销本系列可执行
`python zephyr-suniv-examples/patches/apply.py zephyr revert --series ov5640`。
