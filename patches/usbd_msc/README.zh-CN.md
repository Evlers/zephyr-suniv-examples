# USB MSC INQUIRY 响应字段

简体中文 | [English](README.md)

适用于 Zephyr v4.5.0 的本地补丁，尚未提交上游。

SCSI INQUIRY 的厂商、产品和版本字段均为定长。开启速度优化时，GCC 会对长度等于目标字段宽度的 `strncpy` 发出截断警告。响应结构已清零，使用 `strnlen` 限制读取长度，再用 `memcpy` 复制，可保留原有零填充和满宽字段的全部字符。

用于 `drivers/usb_msc` 的速度优化构建（编译警告作为错误）。
