# counter

timer1 是系统时钟源，只能读取。timer2 支持周期定时、单次定时和一路相对闹钟。

## 构建

```sh
west build -p always -b mangopi_r3/f1c200s \
    -d build/counter \
    zephyr-suniv-examples/drivers/counter
```

## 命令

```text
counter_info
counter_read
counter_alarm 10
timer periodic timer2 10000
timer oneshot timer2 0 10000
timer stop timer2
```

`counter_alarm 10` 设置 10 ms 相对闹钟。timer2 不能同时使用周期回调和闹钟，设置闹钟会清除周期回调。
