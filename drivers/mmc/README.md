# mmc

suniv SDC0 SD/MMC 卡示例：初始化、基本读写和大块压力测试。

## 构建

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

## 命令

```text
mmc_test
mmc_stress
```

## 说明

- SDC0 使用 PF0–PF5，复用功能 2：PF2 CLK、PF3 CMD、PF1/PF0/PF5/PF4 为
  DAT0–DAT3，4-bit 总线。
- MangoPi R3 卡座没有独立卡检测，驱动按“有卡”尝试初始化；Evlers Reel 使用
  PE4 低有效卡检测和上拉。
- `mmc_test` 会备份、写入、校验并恢复最后一个扇区。
- `mmc_stress` 会读 32 MiB，并备份/写入/恢复卡末尾 2 MiB；请使用可擦写的
  测试卡，写入过程中不要拔卡。
