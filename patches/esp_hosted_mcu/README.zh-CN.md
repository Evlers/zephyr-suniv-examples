# esp-hosted-mcu 主机驱动补丁系列

[English](README.md) | 简体中文

Zephyr v4.5.0 的 `drivers/wifi/esp_hosted_mcu` 把发给协处理器的
`wifi_init_config` 写死，并在注释里声称这些字段是与协处理器固件的固定
契约。除 magic 外，这个说法不成立：

- ESP-IDF 对 `wifi_init_config_t` 的说明是“从
  `WIFI_INIT_CONFIG_DEFAULT()` 的默认值出发，按需覆盖”；只有 `magic`
  必须保持 `WIFI_INIT_CONFIG_MAGIC`（`esp_wifi.h` 中 `esp_wifi_init()`
  的 attention 说明）。`WIFI_INIT_CONFIG_DEFAULT()` 的每个字段都来自
  Kconfig。
- 协处理器的 `req_wifi_init()` 会把主机请求里的每个字段复制到自己的
  `esp_wifi_init()` 调用；`get_merged_init_config()` 除
  `cache_tx_buf_num` 和 `feature_caps` 外都采用主机值。后两者由协处理器
  根据自身是否启用 cache TX buffer 决定
  （`coprocessor/features/eh_cp_feat_rpc_ext_v2/src/eh_cp_feat_rpc_ext_v2_handler_req_wifi.c`）。

初始化配置补丁把这些主机可控字段暴露为 `WIFI_ESP_HOSTED_MCU_*` Kconfig，
默认值与原来的硬编码值一致。

## 字段说明

`magic` 不暴露。`cache_tx_buf_num` 和 `feature_caps` 保持协处理器默认值，
由协处理器特殊处理。

其余字段会传给协处理器，是否生效取决于协处理器固件和芯片能力。以
ESP32-C3 协处理器为例：

| Kconfig | ESP32-C3 是否生效 | 说明 |
| --- | --- | --- |
| `..._STATIC_RX_BUF_NUM` | 是 | 非 HE 的 IDF 范围 2..25；每个约 1.6 KiB |
| `..._DYNAMIC_RX_BUF_NUM` | 是 | 0 表示不限 |
| `..._TX_BUF_TYPE` | 是 | 0 静态，1 动态 |
| `..._STATIC_TX_BUF_NUM` | 是 | TX 类型为静态时使用 |
| `..._DYNAMIC_TX_BUF_NUM` | 是 | TX 类型为动态时使用 |
| `..._RX_MGMT_BUF_TYPE` / `..._RX_MGMT_BUF_NUM` | 是 | RX 管理缓冲 |
| `..._CSI` | 是 | C3 有 `SOC_WIFI_CSI_SUPPORT` |
| `..._AMPDU_RX` / `..._AMPDU_TX` | 是 | 对应 IDF `WIFI_AMPDU_*_ENABLED` |
| `..._NVS` | 是 | 校准数据存 NVS |
| `..._NANO` | 是 | nano Wi-Fi 格式 |
| `..._RX_BA_WIN` | 仅 A-MPDU RX 开启时 | `ampdu_rx_enable` 为 0 时不使用 |
| `..._MGMT_SBUF_NUM` | 是 | IDF 最小 6，最大 32 |
| `..._STA_DISCONNECTED_PM` | 是 | 掉线时的 modem sleep |
| `..._ESPNOW_MAX_ENCRYPT_NUM` | 是 | C3 范围 0..17 |
| `..._AMSDU_TX` | 否 | IDF 要求 cache TX buffer >= 2，C3 没有 |
| `..._TASK_CORE_ID` | 只能为 0 | C3 是单核 |
| `..._BEACON_MAX_LEN` | 仅 AP 模式 | STA 模式无影响 |
| `..._TX_HETB_QUEUE_NUM` | 否 | IDF 依赖 `SOC_WIFI_HE_SUPPORT`；C3 非 HE |
| `..._DUMP_HESIGB` | 否 | IDF 依赖 `SOC_WIFI_SUPPORT_5G`；C3 只有 2.4 GHz |

缓冲区数量不能随意填：必须在协处理器 IDF 限制和 RAM 预算内，非法值
可能让 `esp_wifi_init()` 失败。

## 补丁

- `0001-wifi-esp_hosted_mcu-expose-wifi-init-config.patch`：把协处理器的
  Wi-Fi 初始化字段暴露为 `WIFI_ESP_HOSTED_MCU_*` Kconfig。
- `0002-drivers-misc-esp_hosted_mcu-spi-queue-received-frames.patch`：把
  SPI 的单个接收 stash 改成帧队列。主机发送期间收到的帧会排队，不会因为
  上一个帧还没被取走而丢弃；深度由
  `CONFIG_ESP_HOSTED_MCU_SPI_RX_QUEUE_DEPTH` 控制（默认 8）。
- `0003-wifi-esp_hosted_mcu-add-band-mode.patch`：新增
  `WIFI_ESP_HOSTED_MCU_BAND_MODE_{AUTO,2G,5G}` 选择，在 Wi-Fi start 后
  下发 `SetBandMode`，并按 channel 推导 scan/status 的 band。
- `0004-drivers-misc-esp_hosted_mcu-make-rpc-timeouts-configurable.patch`：
  把 RPC 响应超时和扫描完成超时暴露为
  `ESP_HOSTED_MCU_RPC_TIMEOUT_MS`（默认 5000）和
  `ESP_HOSTED_MCU_SCAN_TIMEOUT_MS`（默认 10000）。ESP32-C5 双频扫描需要
  30000/40000。

## 应用或回退

补丁由 `patches/apply.py` 和其他系列一起统一应用。在工作区根目录、Zephyr
检出为 v4.5.0 时执行：

```sh
python zephyr-suniv-examples/patches/apply.py zephyr
```

只处理本系列时加 `--series esp_hosted_mcu`；回退时再加 `revert`：

```sh
python zephyr-suniv-examples/patches/apply.py zephyr revert --series esp_hosted_mcu
```

脚本会暂存它应用的改动，因此检出目录里的 `git status` 会显示这些文件。
