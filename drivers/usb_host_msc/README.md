# usb_host_msc

MangoPi R3 以 USB Host 模式只读访问 U 盘。支持 512 字节逻辑扇区的 FAT12、FAT16、FAT32，
不支持 exFAT。

**用 J3 或独立 5 V 电源给板子供电，U 盘接 J2。** J2 的 VBUS 直连 VCCIN，
没有开关或过流保护。确认供电后再接低功耗 U 盘，异常发热时立即断电。

## 构建

```sh
west build -p always -b mangopi_r3/f1c200s -d build/usb-host \
    zephyr-suniv-examples/drivers/usb_host_msc
```

## 命令

```text
umsc info            # INQUIRY 字符串、容量、FAT 类型
umsc mount           # 挂载 FAT 卷
umsc ls /            # 根目录
umsc ls /DIR         # 子目录
umsc cat /FILE.TXT   # 读取文件并打印大小、CRC32、前 16 字节
umsc reset           # 重新发 BOT reset
```

换盘、复位或读取失败后，下一次 `umsc ls` 或 `umsc cat` 会重新挂载。
`umsc cat` 仅在簇链有效且完整读完文件时输出 CRC32。
