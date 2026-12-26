# USB MSC INQUIRY 响应字段与端点关闭

简体中文 | [English](README.md)

适用于 Zephyr v4.5.0 的 USB MSC 设备模式，包括 [RAM 盘示例](../../drivers/usb_msc/README.md)
和媒体共享。按[补丁说明](../README.zh-CN.md)应用 `usbd_msc` 系列。

- `0001` 保留 INQUIRY 定长字段的完整内容和零填充，避免速度优化构建中的截断警告。
- `0002` 在端点关闭时回收已取消的传输，避免向已停用的端点重新提交请求。
