# usb_host_msc

MangoPi R3（F1C200s/suniv）USB OTG Host 模式的 U 盘只读示例。MUSB 控制器
切到 A-device，枚举 J2 上的 USB Mass Storage 设备；通过 `USBH_MSC_DISK`
磁盘接口和 ELM FatFs 只读挂载 U 盘并执行 shell 命令。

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

## 说明

- J2 的 VBUS 直连 VCCIN，板上没有 VBUS 开关、限流或 ID/VBUS 检测；Host
  模式由固件强制 A-device。
- **不要用 J2 给板子供电的同时再在 J2 上接 U 盘**。用 J3 console 或独立
  5 V 给板子供电，再从 J2 接 U 盘；上电前确认 J2 VBUS 约 5 V。
- VBUS 无过流保护，建议使用低功耗 U 盘，异常发热立即断电。
- 只读实现：MSC class 只有 TEST UNIT READY、INQUIRY、READ CAPACITY(10)、
  READ(10)；`USBH_MSC_DISK` 磁盘层拒绝写/擦除（`-EROFS`），ELM FatFs 以只读
  模式编译并禁用格式化。支持 FatFs 支持的 FAT12/FAT16/FAT32 和 512 字节
  逻辑块，不支持 exFAT 和写操作。
- 挂载绑定到当前 U 盘的附件 ID。`umsc mount` 和 `umsc cat` 在挂载完成后及
  输出成功 CRC 前复核 `media_id`；命令结束检测到附件失效、换盘、重新枚举、
  BOT reset 或读取/FAT I/O 错误（如 `-EIO`）时卸载旧卷并放弃旧几何，下一条
  `umsc ls`/`umsc cat` 自动重新挂载。失败命令不输出成功 CRC，读取过程中换盘
  不会拼接两块盘的数据；`umsc info` 不显示旧卷几何。
- `umsc cat` 在读取前校验 FAT12/FAT16/FAT32 簇链（检测簇环、提前 EOC、坏簇
  和越界簇），读取后比对累计读取字节数与文件大小；只有簇链有效且完整读完
  才输出 CRC32，截断/提前 EOF 会作为错误处理。
