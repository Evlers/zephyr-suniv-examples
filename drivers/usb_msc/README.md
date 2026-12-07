# usb_msc

MangoPi R3（F1C200s/suniv）USB OTG device 模式的 Mass Storage 示例。设备暴露
一个由专用 4 MiB RAM disk 支撑的 SCSI LUN，不挂载文件系统。

## 构建

```sh
west build -p always -b mangopi_r3/f1c200s -d build/usb-msc \
    zephyr-suniv-examples/drivers/usb_msc
```

## 命令

```text
msc info                 # 磁盘几何
msc fill <lba> <count>   # 写入测试模式：byte(i) = (i*37 + 11) & 0xff
msc crc <lba> <count>    # 读取并打印 CRC32
msc verify <lba> <count> # 与测试模式逐字节比较
```

## 说明

- RAM disk 为 512 B × 8192 = 4 MiB，位于 `.bss`，每次复位后清空。
- 宿主看到的是可移动裸磁盘，可能提示“需要格式化”，**不要格式化**；示例
  直接按 LBA 读写。
- 宿主侧测试时先按 VID:PID `2fe3:0002`、型号 `MangoPi R3 MSC RAM` 和
  4194304 字节容量确认设备，只写测试 LBA。
