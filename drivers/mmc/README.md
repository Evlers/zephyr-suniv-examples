# mmc

suniv SDC0 SD/MMC 卡测试：初始化、基本读写、大块传输和稳定性压力测试。

## 硬件/驱动

- SDC0 使用 PF0–PF5，复用功能 2：
  - PF2 `SDC0_CLK`、PF3 `SDC0_CMD`
  - PF1 `SDC0_D0`、PF0 `SDC0_D1`、PF5 `SDC0_D2`、PF4 `SDC0_D3`
- 4-bit 总线；MangoPi R3 卡座没有独立 CD 引脚，驱动按“有卡”尝试初始化；
  Evlers Reel 使用 PE4 低有效卡检测，并在 `cd-gpios` 中使能上拉；
- 驱动：`sdhc_suniv`，binding `allwinner,suniv-mmc`；
- 控制器使用内部 IDMAC，描述符地址是字节地址；
- 初始化时钟 400 kHz，识别后切换到 25 MHz High Speed；
- `clocks`/`resets`/`pinctrl-0` 分别引用 CCU、复位和 PIO。

## 测试

构建：

```sh
# MangoPi R3
west build -b mangopi_r3/f1c200s \
    -d zephyr-suniv-examples/build/mmc \
    zephyr-suniv-examples/drivers/mmc

# Evlers Reel（4-bit SDC0 + PE4 卡检测）
west build -b evlers_reel/f1c100s \
    -d zephyr-suniv-examples/build/evlers-reel-mmc \
    zephyr-suniv-examples/drivers/mmc
```

启动后会自动执行一次 `mmc_test`，也可以从 shell 重新执行：

```text
mmc_test
```

`mmc_test` 内容：

1. `disk_access_init()` 初始化卡并读取容量；
2. 读 0 号扇区，检查 `0x55 0xaa` 签名；
3. 连续读 64 个扇区两次，比较 CRC；
4. 备份最后一个扇区，写入测试图案、读回比较，再恢复原数据。

大数据量压力测试：

```text
mmc_stress
```

`mmc_stress` 内容：

1. 每次按 256 KiB（打满 64 个 4 KiB IDMAC 描述符）读，8 MiB × 4 次，
   比较每轮 CRC；
2. 用非对齐 buffer 读 8 个扇区，与对齐读比较；
3. 备份卡末尾 2 MiB，按 256 KiB 分块写入图案、读回比较，再恢复原数据并
   校验恢复后的 CRC。

写测试只使用卡末尾区域，测试结束会恢复原内容。

## 实测结果（2026-12-01，MangoPi R3）

以下结果是 MangoPi R3 SDC0 卡座的结果；Evlers Reel 使用 4-bit TF 槽
（PE4 卡检测）。

基本测试：

- 卡容量：`61270016` 个 512 B 扇区（29917 MiB）；
- 0 号扇区签名：`55aa`；
- 两次 64 扇区读 CRC 都是 `62e2484f`；
- 末扇区写入/读回/恢复全部通过；
- `mmc_test` 连续多次 `PASS (0 failures)`。

压力测试：

- 32 MiB 读（8 MiB × 4）CRC 都是 `b28261f3`；
- 稳态耗时约 `3460 ms`，首次运行 `12450 ms`；
- 非对齐 8 扇区读数据一致；
- 末尾 2 MiB（sector `61265920`）写入/读回/恢复通过；
- `mmc_stress` 连续多次 `PASS (0 failures)`。

## 串口记录

<details>
<summary>mmc_test</summary>

```text
uart:~$ mmc_test
mmc: starting test
mmc: 61270016 sectors of 512 bytes (29917 MiB)
mmc: sector 0 signature 55aa
mmc: first read crc 62e2484f, second read crc 62e2484f
mmc: PASS (0 failures)
```

</details>

<details>
<summary>mmc_stress</summary>

```text
uart:~$ mmc_stress
mmc_stress: starting
mmc_stress: read 8 MiB x 4, crc b28261f3, 3460 ms
mmc_stress: write/restore 2 MiB at sector 61265920, ok
mmc_stress: PASS (0 failures)
```

</details>
