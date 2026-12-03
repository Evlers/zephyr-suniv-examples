# watchdog

suniv F1C100s/F1C200s 硬件看门狗测试。示例不会在启动时自动使能看门狗，
只有显式执行 `wdt_test start <ms>` 才会安装 timeout 并开始喂狗。

## 硬件

- 控制器：suniv WDT，寄存器基址 `0x01c20ca0`；
- 超时档位：1000、2000、3000、4000、5000、6000、8000、10000、12000、
  14000、16000 ms；code 0 是 `sys_reboot` 使用的最短复位档位，不通过 API 暴露；
- 响应：SoC reset；不支持喂狗窗口、回调阶段、睡眠/调试暂停；
- `sys_reboot` 仍使用 code 0 的最短复位档位，`fel` 语义不变。

驱动只接受 `WDT_FLAG_RESET_SOC`、`callback == NULL`、`window.min == 0`；
其他选项返回 `-ENOTSUP`，超过 16 s 或 0 的请求返回 `-EINVAL`。

## 构建

```sh
west build -p always -b lichee_nano/f1c100s -d build/nano-watchdog \
    zephyr-suniv-examples/drivers/watchdog
```

产物在 `build/nano-watchdog/zephyr/zephyr.bin`。

## 测试命令

```text
wdt_test info
wdt_test start 2000
wdt_test status
wdt_test stop
wdt_test disable
```

- `start`：安装 timeout、启用 WDT，并启动周期为 `timeout/3` 的喂狗定时器；
- `stop`：停止喂狗，WDT 保持使能，应在 timeout 后复位；
- `disable`：停止喂狗并关闭 WDT；
- `status`：显示是否 armed、请求的超时和喂狗次数。

## 验收

1. `wdt_test start 2000` 后保持运行超过 4 s，`wdt_test status` 正常，不复位；
2. `wdt_test stop` 后记录到复位的实际时间，并检查重启后的 bootloader/Zephyr
   启动日志；
3. `wdt_test start 2000` → `wdt_test disable` 后等待超过 4 s，不复位；
4. `wdt_test disable` 后执行 `fel`，确认仍能回到 FEL；
5. `wdt_test start 20000` 和 `wdt_test start 0` 应分别返回 `-EINVAL`。

## 注意

- `CONFIG_WDT_DISABLE_AT_BOOT=y` 会在驱动初始化时关闭残留的看门狗；示例的
  `main()` 也会再调用一次 `wdt_disable()`，避免 WDT 复位后陷入循环；
- 板级 defconfig 不启用 WDT，只有本示例的 `prj.conf` 显式启用。

## 实测（2026-12-02，Lichee Nano）

- `wdt_test info`：`watchdog@1c20ca0`，档位
  `1000 2000 3000 4000 5000 6000 8000 10000 12000 14000 16000 ms`；
- `wdt_test start 20000` → `install_timeout(20000) failed: -22`；
  `wdt_test start 0` → `invalid timeout: 0`；
- `wdt_test start 2000` 后持续喂狗 5 s（> 2×2 s），
  `wdt_test status` 为 `state=armed ... feeds=7`，未复位；
- `wdt_test stop` 后实测 **2.206 s** 复位；复位后串口依次输出
  bootloader banner、`Detected DRAM: 32 MiB`、container 装载和
  `*** Booting Zephyr OS build v4.5.0 ***`；
- `wdt_test start 2000` → `wdt_test disable` 后等待 5 s 未复位，
  `wdt_test status` 为 `state=idle`；
- disable 后再次 start/disable，然后 `fel`，`xfel version` 重新枚举成功；
- F1C200s（MangoPi R3）仅完成构建验证，未上板计时。

日志：`.claude/records/watchdog-2026-12-02/`。
