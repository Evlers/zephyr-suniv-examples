# usb_msc

通过 USB 向电脑提供 4 MiB RAM 裸盘，复位后内容清空。**电脑提示格式化时请取消。**
按 VID:PID `2fe3:0002` 和容量确认设备，只访问测试扇区。需要向 TF 卡传文件时，
使用[音频应用的 USB MSC 模式](../../applications/audio/README.md#通过-usb-msc-向-tf-卡复制文件)。

## 构建

先应用 [Zephyr 补丁](../../patches/README.zh-CN.md)。默认配置优先电脑写入，使用 Bulk OUT 双缓冲。

```sh
west build -p always -b mangopi_r3/f1c200s -d build/usb-msc \
    zephyr-suniv-examples/drivers/usb_msc
```

Reel 上要兼顾读写，可选择 `balanced.conf`，启用 Bulk IN 双缓冲和 4 KiB SCSI 缓冲。

```sh
west build -p always -b evlers_reel/f1c100s -d build/usb-msc-balanced \
    zephyr-suniv-examples/drivers/usb_msc -- -DEXTRA_CONF_FILE=balanced.conf
```

需要加速电脑读取时，可启用高速 Bulk IN DMA。

```sh
west build -b evlers_reel/f1c100s -d build/msc-dma \
    zephyr-suniv-examples/drivers/usb_msc -- -DEXTRA_CONF_FILE=balanced.conf \
    -DCONFIG_DMA=y -DCONFIG_UDC_MUSB_SUNIV_DMA=y
```

USB 的 IN/OUT 共用 DDMA1（通道 5），避免与其它外设冲突。
接收 DMA 可另加 `-DCONFIG_UDC_MUSB_SUNIV_DMA_OUT=y`。以写入为主时建议保留默认 PIO。

## 命令

每个逻辑块 512 字节，LBA 范围为 0–8191。

```text
msc info                 # 磁盘几何
msc fill <lba> <count>   # 写入测试模式：byte(i) = (i*37 + 11) & 0xff
msc crc <lba> <count>    # 读取并打印 CRC32
msc verify <lba> <count> # 与测试模式逐字节比较
```
