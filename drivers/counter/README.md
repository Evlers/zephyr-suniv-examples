# counter

suniv timer1/timer2 counter 示例。timer1 是系统 clocksource，只读；timer2 支持
free-running、periodic、one-shot 和单通道相对 alarm。

## 构建

```sh
west build -p always -b mangopi_r3/f1c200s \
    -d zephyr-suniv-examples/build/counter \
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

## 说明

- timer1 只读，不能重配置或用作 alarm；它必须保持为 system clocksource。
- timer2 的 alarm 是相对模式，同一时刻只支持一个 alarm channel。
- timer2 的 periodic top callback 与 alarm 不能同时启用，设置 alarm 会清掉
  periodic top callback。
- timer1/timer2 都运行在 12 MHz（24 MHz / 2），与 system tick 一致。
