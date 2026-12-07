# watchdog

suniv F1C100s/F1C200s 硬件看门狗示例。启动时不会自动使能看门狗，只有显式
执行 `wdt_test start <ms>` 才会安装 timeout 并开始喂狗。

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

- `start` 安装 timeout、启用 WDT，并按 `timeout/3` 周期喂狗。
- `stop` 停止喂狗但保持 WDT 使能，超时后 SoC 会复位。
- `disable` 停止喂狗并关闭 WDT。
- 超时档位 1000～16000 ms；0 或超过 16 s 返回 `-EINVAL`。
- `CONFIG_WDT_DISABLE_AT_BOOT=y` 会在初始化时关闭残留看门狗。
