# Zephyr 补丁系列

本目录的补丁用于修改示例所构建的 Zephyr 检出。`west update` 后在工作区根目录执行：

```sh
python zephyr-suniv-examples/patches/apply.py zephyr
python zephyr-suniv-examples/patches/apply.py zephyr status
```

| 系列 | 目标 | 使用方 | 上游状态 |
| --- | --- | --- | --- |
| [esp_hosted_mcu](esp_hosted_mcu/README.zh-CN.md) | Zephyr v4.5.0 | `applications/esp-hosted`；`applications/reel_diagnostics`（计划中） | `0001` 仅本地；`0002`-`0004` 待上游 |
| [usbd_hid](usbd_hid/README.zh-CN.md) | Zephyr v4.5.0 | `drivers/usb_hid` | 本地修复，取消 OUT 传输后停止重新入队 |
| [usbd_msc](usbd_msc/README.zh-CN.md) | Zephyr v4.5.0 | `drivers/usb_msc`, `applications/video_player` | 本地修复 INQUIRY 定长字段与端点关闭时的传输取消 |
