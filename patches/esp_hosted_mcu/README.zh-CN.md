# esp-hosted-mcu 主机驱动补丁系列

[English](README.md) | 简体中文

适用于 Zephyr v4.5.0 的 [ESP-Hosted 示例](../../applications/esp-hosted/README.md)。
[应用或回退补丁](../README.zh-CN.md)时使用 `--series esp_hosted_mcu`。

| 补丁 | 用途 |
|---|---|
| 0001 | 通过 `WIFI_ESP_HOSTED_MCU_*` 配置 Wi-Fi 初始化参数，保留原默认值 |
| 0002 | SPI 接收队列，`CONFIG_ESP_HOSTED_MCU_SPI_RX_QUEUE_DEPTH` 默认 8 帧 |
| 0003 | `CONFIG_WIFI_ESP_HOSTED_MCU_BAND_MODE_{AUTO,2G,5G}` 选择频段 |
| 0004 | `CONFIG_ESP_HOSTED_MCU_RPC_TIMEOUT_MS` 和 `CONFIG_ESP_HOSTED_MCU_SCAN_TIMEOUT_MS` 分别控制 RPC 和扫描超时 |

## ESP32-C3 参数

以下选项共用 `CONFIG_WIFI_ESP_HOSTED_MCU_` 前缀。`magic` 固定，
`cache_tx_buf_num` 和 `feature_caps` 由协处理器决定。缓冲数量须符合 ESP-IDF 范围和可用内存，
否则 `esp_wifi_init()` 可能失败。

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
