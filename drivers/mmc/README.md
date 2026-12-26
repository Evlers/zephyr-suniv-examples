# mmc

suniv SDC0 SD/MMC 卡示例：初始化、基本读写和大块压力测试。

**上电后会自动写入 TF 卡的最后一个扇区。** 仅使用已备份的测试卡。启动自检和两条测试命令都会尝试恢复原数据，期间不要断电或拔卡。

## 构建

```sh
# MangoPi R3
west build -b mangopi_r3/f1c200s \
    -d build/mmc \
    zephyr-suniv-examples/drivers/mmc

# Evlers Reel（4-bit SDC0 + PE4 卡检测）
west build -b evlers_reel/f1c100s \
    -d build/evlers-reel-mmc \
    zephyr-suniv-examples/drivers/mmc
```

## 命令

```text
mmc_test      # 备份、写入、校验并恢复最后一个扇区
mmc_stress    # 读 32 MiB，再备份、写入并恢复卡末尾 2 MiB
```

## 说明

- SDC0 使用 PF0–PF5，复用功能 2：PF2 CLK、PF3 CMD、PF1/PF0/PF5/PF4 为
  DAT0–DAT3，4-bit 总线。
- MangoPi R3 卡座没有独立卡检测，驱动按“有卡”尝试初始化；Evlers Reel 使用
  PE4 低有效卡检测和上拉。
