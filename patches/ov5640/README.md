# OV5640 DVP YUYV output

[简体中文](README.zh-CN.md) | English

The [CSI example](../../drivers/csi/README.md) can capture and display RGB565
with Zephyr v4.5.0 as shipped. Apply this series for YUYV capture and hardware
colour conversion during preview.

The [patch](0001-drivers-video-ov5640-add-DVP-YUYV-output.patch) adds YUYV
at 160×120, 320×240 and 480×272 to the DVP mode table. It also changes the
shared YUYV register setting (`0x4300`) from `0x3f` to `0x30` for
`Y0 U0 Y1 V0` byte order. This setting also affects CSI-2 users of the same
Zephyr driver. The R3 example uses parallel DVP.

Run from the workspace root. Applying the series stages the changes in Zephyr.
If an earlier workspace already applied this patch, check its status first.

```sh
python zephyr-suniv-examples/patches/apply.py zephyr status --series ov5640
python zephyr-suniv-examples/patches/apply.py zephyr --series ov5640
```

To remove only this series, run
`python zephyr-suniv-examples/patches/apply.py zephyr revert --series ov5640`.
