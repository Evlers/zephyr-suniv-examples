# Zephyr 补丁系列

简体中文 | [English](README.md)

补丁适用于 Zephyr v4.5.0。`west update` 后在工作区根目录执行以下命令。
脚本会在 Zephyr 仓库暂存所应用的修改。

```sh
python zephyr-suniv-examples/patches/apply.py zephyr
python zephyr-suniv-examples/patches/apply.py zephyr status
```

| 补丁 | 使用场景 |
|---|---|
| [esp_hosted_mcu](esp_hosted_mcu/README.zh-CN.md) | ESP-Hosted 的 Wi-Fi 配置、SPI 接收队列和双频扫描 |
| [usbd_hid](usbd_hid/README.zh-CN.md) | USB HID 设备停止接收时取消传输 |
| [usbd_msc](usbd_msc/README.zh-CN.md) | USB MSC 设备模式，包括 RAM 盘和媒体共享 |
| [ov5640](ov5640/README.zh-CN.md) | CSI 示例的 OV5640 DVP YUYV 输出，RGB565 模式可跳过 |

只处理一个系列时，追加 `--series <名称>`。例如，回退 HID 补丁可执行
`python zephyr-suniv-examples/patches/apply.py zephyr revert --series usbd_hid`。
