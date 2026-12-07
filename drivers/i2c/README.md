# i2c

TWI0（I2C0）中断驱动示例。板上可测试器件是 NS2009 电阻触摸控制器
（7 位地址 `0x48`）。

## 构建

```sh
west build -p always -b mangopi_r3/f1c200s \
    -d zephyr-suniv-examples/build/i2c \
    zephyr-suniv-examples/drivers/i2c
```

## 命令

```text
device list
i2c_ns2009 5
i2c_nack
i2c_recover
i2c_async 256
i2c_async_busy
i2c_async_nack
i2c_long_read 128
i2c_multi
i2c_rates
i2c_stall
i2c_async_stall
i2c_stats
stats list
```

## 说明

- TWI0：PD0=SDA、PD12=SCL，复用功能 3；100 kHz 默认，可切到 400 kHz。
- NS2009 地址 `0x48`；它没有 ID/寄存器文件，命令只选择 ADC 输入。
- `i2c_stall` / `i2c_async_stall` 会主动拉低 SCL 制造超时，用于验证恢复路径。
- 长写未测试：NS2009 写命令后的额外字节行为不明确，示例按只读原则只做
  长读。
