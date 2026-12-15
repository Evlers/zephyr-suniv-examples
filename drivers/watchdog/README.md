# watchdog

suniv F1C100s/F1C200s 硬件看门狗示例。启动时自动启用 10 s 超时，
main 每 200 ms 检查串口 Shell 是否正常处理事件，再决定是否喂狗。

## 构建

```sh
west build -p always -b lichee_nano/f1c100s -d build/nano-watchdog \
    zephyr-suniv-examples/drivers/watchdog
```

## 命令

```text
wdt_test info
wdt_test start 2000
wdt_test status
wdt_test stop
wdt_test disable
```

## 说明

- `start <ms>` 替换当前超时，重新计数。请求范围为 1～16000 ms，
  硬件向上取整到支持的档位，最小 1000 ms。无效请求保留原配置。
- `stop` 停止喂狗并保持看门狗启用，等待硬件复位。
- `disable` 显式关闭看门狗，直到再次执行 `start` 或重启。
- `status` 显示当前状态、请求的超时和成功喂狗次数。
