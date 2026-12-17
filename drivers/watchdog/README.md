# watchdog

suniv F1C100s/F1C200s 硬件看门狗示例。启动时关闭看门狗，执行
`wdt_test start <ms>` 后由 main 每 200 ms 喂狗一次。使用默认关闭看门狗的
Bootloader，避免在测试开始前启动计时。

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
wdt_test disable
```

## 说明

- `start <ms>` 替换当前超时，重新计数。请求范围为 1～16000 ms，
  硬件向上取整到支持的档位，最小 1000 ms。无效请求保留原配置。
- 单独验证复位时先执行 `wdt_test start 2000`，再执行 `wdt_test stop`。
  后者停止喂狗并保持计时，超时后硬件复位，DDR 临时镜像会丢失。
- `disable` 显式关闭看门狗，直到再次执行 `start`。
- `status` 显示当前状态、请求的超时和成功喂狗次数。
