# usb_msc

MangoPi R3（F1C200s/suniv）USB OTG device 模式的 Mass Storage 示例。设备暴露
一个由专用 4 MiB RAM disk 支撑的 SCSI LUN，不挂载文件系统。

## 构建

先按[补丁说明](../../patches/README.zh-CN.md)应用 Zephyr v4.5.0 补丁。
速度优化构建使用 `usbd_msc` 补丁处理 SCSI INQUIRY 的定长字段。

```sh
west build -p always -b mangopi_r3/f1c200s -d build/usb-msc \
    zephyr-suniv-examples/drivers/usb_msc
```

## 吞吐配置

默认配置侧重电脑向 RAM 盘写入，使用 Bulk OUT 双缓冲和 1 KiB SCSI 缓冲区。
需要兼顾从 RAM 盘读取时，使用 Bulk IN 双缓冲和 4 KiB SCSI 缓冲区。

```sh
west build -p always -b evlers_reel/f1c100s -d build/usb-msc-balanced \
    zephyr-suniv-examples/drivers/usb_msc -- -DEXTRA_CONF_FILE=balanced.conf
```

控制器 FIFO 和 SCSI 缓冲区分别位于片上 SRAM 和应用内存。高速模式下，
EP0 占用 64 字节，两个 Bulk 端点各占 512 字节，给一个方向配置双缓冲后
总共需要 1600 字节。全速模式维持单缓冲。

### 使用 DMA 加速主机读取

在上述均衡配置上启用高速 Bulk IN 异步 DMA，保留 OUT 的 PIO 路径。

```sh
west build -b evlers_reel/f1c100s -d build/msc-dma \
    zephyr-suniv-examples/drivers/usb_msc -- -DEXTRA_CONF_FILE=balanced.conf \
    -DCONFIG_DMA=y -DCONFIG_UDC_MUSB_SUNIV_DMA=y
```

默认设备树为 USB 分配通道 5（DDMA1），请求号 4。该通道由 IN 和 OUT 共享，
请勿同时分配给其他外设。高速 Bulk IN 从缓存行对齐的 SDRAM 缓冲区传输，
至少两个完整的 512 字节包才启动 DMA。控制传输、短包、未对齐数据仍用 PIO。

如需启用接收 DMA，可另加 `-DCONFIG_UDC_MUSB_SUNIV_DMA_OUT=y`。
OUT 仅在 RXRDY 后搬运一个完整包；逐包配置和中断开销较高，以写入吞吐为主时
建议保留默认的 OUT 双缓冲和 PIO。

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
