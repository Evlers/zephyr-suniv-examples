# usb_host_msc

MangoPi R3（F1C200s/suniv）USB OTG Host 模式的 U 盘只读示例。MUSB 控制器
切到 A-device，枚举 J2 上的 USB Mass Storage 设备，并提供只读 FAT16/FAT32
解析和 shell 命令。

## 构建

```sh
west build -p always -b mangopi_r3/f1c200s -d build/usb-host \
    zephyr-suniv-examples/drivers/usb_host_msc
```

## 命令

```text
umsc info            # INQUIRY 字符串、容量、FAT 类型
umsc mount           # 挂载 FAT16/FAT32
umsc ls /            # 根目录
umsc ls /DIR         # 子目录
umsc cat /FILE.TXT   # 读取文件并打印大小、CRC32、前 16 字节
umsc reset           # 重新发 BOT reset
```

## 说明

- J2 的 VBUS 直连 VCCIN，板上没有 VBUS 开关、限流或 ID/VBUS 检测；Host
  模式由固件强制 A-device。
- **不要用 J2 给板子供电的同时再在 J2 上接 U 盘**。用 J3 console 或独立
  5 V 给板子供电，再从 J2 接 U 盘；上电前确认 J2 VBUS 约 5 V。
- VBUS 无过流保护，建议使用低功耗 U 盘，异常发热立即断电。
- 只读实现：只有 TEST UNIT READY、INQUIRY、READ CAPACITY(10)、READ(10)；
  支持 FAT16/FAT32、512 字节逻辑块，不支持 exFAT/FAT12 和写操作。
