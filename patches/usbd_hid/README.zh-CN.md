# USB HID OUT 传输取消处理

简体中文 | [English](README.md)

适用于 Zephyr v4.5.0 的 [USB HID 示例](../../drivers/usb_hid/README.md)。
按[补丁说明](../README.zh-CN.md)应用 `usbd_hid` 系列。

关闭端点时，`0001` 释放因 `-ECONNABORTED` 取消的 OUT 请求，避免重新提交到已关闭的端点。
下一次配置接口时恢复接收。
