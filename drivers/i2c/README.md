# i2c

TWI0（I2C0）中断驱动示例。板上可测试器件是 NS2009 电阻触摸控制器
（7 位地址 `0x48`）。

## 构建

```sh
west build -p always -b mangopi_r3/f1c200s \
    -d build/i2c \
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

## 接线与限制

- TWI0 使用 PD0（SDA）、PD12（SCL），默认 100 kHz，可切换至 400 kHz。
- NS2009 的写命令选择 ADC 输入，不支持普通寄存器寻址。本例仅演示长读。
- `i2c_stall` 和 `i2c_async_stall` 会主动拉低 SCL，确认总线空闲后再执行。
