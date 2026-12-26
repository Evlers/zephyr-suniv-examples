# esp-hosted-mcu host driver patch series

[简体中文](README.zh-CN.md) | English

For the [ESP-Hosted example](../../applications/esp-hosted/README.md) on Zephyr v4.5.0.
Use `--series esp_hosted_mcu` to [apply or revert](../README.md) this series.

| Patch | Purpose |
|---|---|
| 0001 | Expose Wi-Fi initialization parameters through `WIFI_ESP_HOSTED_MCU_*` with the original defaults |
| 0002 | Queue SPI receive frames with `CONFIG_ESP_HOSTED_MCU_SPI_RX_QUEUE_DEPTH` (default 8) |
| 0003 | Select a band with `CONFIG_WIFI_ESP_HOSTED_MCU_BAND_MODE_{AUTO,2G,5G}` |
| 0004 | Set RPC and scan timeouts with `CONFIG_ESP_HOSTED_MCU_RPC_TIMEOUT_MS` and `CONFIG_ESP_HOSTED_MCU_SCAN_TIMEOUT_MS` |

## ESP32-C3 options

The options below share the `CONFIG_WIFI_ESP_HOSTED_MCU_` prefix. The magic value is fixed.
The coprocessor controls `cache_tx_buf_num` and `feature_caps`. Keep buffer counts within
ESP-IDF limits and available RAM to avoid `esp_wifi_init()` failures.

| Kconfig | Effective on ESP32-C3 | Note |
| --- | --- | --- |
| `..._STATIC_RX_BUF_NUM` | yes | IDF range 2..25 for non-HE; ~1.6 KiB each |
| `..._DYNAMIC_RX_BUF_NUM` | yes | 0 means unlimited |
| `..._TX_BUF_TYPE` | yes | 0 static, 1 dynamic |
| `..._STATIC_TX_BUF_NUM` | yes | used when TX type is static |
| `..._DYNAMIC_TX_BUF_NUM` | yes | used when TX type is dynamic |
| `..._RX_MGMT_BUF_TYPE` / `..._RX_MGMT_BUF_NUM` | yes | RX management buffers |
| `..._CSI` | yes | C3 has `SOC_WIFI_CSI_SUPPORT` |
| `..._AMPDU_RX` / `..._AMPDU_TX` | yes | IDF `WIFI_AMPDU_*_ENABLED` |
| `..._NVS` | yes | store calibration in NVS |
| `..._NANO` | yes | nano Wi-Fi format |
| `..._RX_BA_WIN` | when A-MPDU RX on | unused when `ampdu_rx_enable` is 0 |
| `..._MGMT_SBUF_NUM` | yes | IDF minimum 6, maximum 32 |
| `..._STA_DISCONNECTED_PM` | yes | modem sleep while disconnected |
| `..._ESPNOW_MAX_ENCRYPT_NUM` | yes | 0..17 on C3 |
| `..._AMSDU_TX` | no | IDF requires cache TX buffers >= 2; C3 has none |
| `..._TASK_CORE_ID` | 0 only | C3 is single-core |
| `..._BEACON_MAX_LEN` | AP only | no effect in station mode |
| `..._TX_HETB_QUEUE_NUM` | no | IDF depends on `SOC_WIFI_HE_SUPPORT`; C3 is non-HE |
| `..._DUMP_HESIGB` | no | IDF depends on `SOC_WIFI_SUPPORT_5G`; C3 is 2.4 GHz |
