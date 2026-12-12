# esp-hosted-mcu host driver patch series

[简体中文](README.zh-CN.md) | English

Zephyr v4.5.0's `drivers/wifi/esp_hosted_mcu` fills the `wifi_init_config`
sent to the coprocessor with hardcoded values. Its comment claims the fields
are a fixed contract with the coprocessor firmware. That is wrong except for
the magic word:

- ESP-IDF documents `wifi_init_config_t` as a set of defaults to overwrite:
  start from `WIFI_INIT_CONFIG_DEFAULT()` and change the fields you need;
  only `magic` must remain `WIFI_INIT_CONFIG_MAGIC` (`esp_wifi.h`,
  `esp_wifi_init()` attention note). Every field in `WIFI_INIT_CONFIG_DEFAULT()`
  is a Kconfig value.
- The coprocessor's `req_wifi_init()` copies every field from the host
  request into its own `esp_wifi_init()` call. `get_merged_init_config()`
  takes host values for every field except `cache_tx_buf_num` and
  `feature_caps`, which it decides itself depending on whether the CP build
  enables cache TX buffers
  (`coprocessor/features/eh_cp_feat_rpc_ext_v2/src/eh_cp_feat_rpc_ext_v2_handler_req_wifi.c`).

The init-config patch exposes the host-controlled fields as
`WIFI_ESP_HOSTED_MCU_*` Kconfig options. Defaults match the previous hardcoded
values.

## Field notes

`magic` is not exposed. `cache_tx_buf_num` and `feature_caps` are left at the
coprocessor default because the coprocessor handles them specially.

The remaining fields are passed to the coprocessor and honored according to
the coprocessor build and chip capabilities. For the ESP32-C3 coprocessor:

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

Buffer counts are not free-form: keep them within the coprocessor's IDF
limits and RAM budget. Invalid values can make `esp_wifi_init()` fail.

## Patches

- `0001-wifi-esp_hosted_mcu-expose-wifi-init-config.patch`: expose the
  coprocessor Wi-Fi init fields as `WIFI_ESP_HOSTED_MCU_*` Kconfig options.
- `0002-drivers-misc-esp_hosted_mcu-spi-queue-received-frames.patch`: replace
  the single SPI receive stash with a frame queue. A frame received while the
  host is transmitting is queued instead of dropped when the previous one has
  not been collected yet; the depth is
  `CONFIG_ESP_HOSTED_MCU_SPI_RX_QUEUE_DEPTH` (default 8).
- `0003-wifi-esp_hosted_mcu-add-band-mode.patch`: add the
  `WIFI_ESP_HOSTED_MCU_BAND_MODE_{AUTO,2G,5G}` choice, send `SetBandMode`
  after Wi-Fi start, and derive the scan/status band from the channel.
- `0004-drivers-misc-esp_hosted_mcu-make-rpc-timeouts-configurable.patch`:
  expose the RPC response and scan completion timeouts as
  `ESP_HOSTED_MCU_RPC_TIMEOUT_MS` (default 5000) and
  `ESP_HOSTED_MCU_SCAN_TIMEOUT_MS` (default 10000). An ESP32-C5 dual-band
  scan needs 30000/40000.

## Apply or revert

The patches are applied by the shared runner in `patches/apply.py`, together
with every other series. From the workspace root, with the Zephyr checkout at
v4.5.0:

```sh
python zephyr-suniv-examples/patches/apply.py zephyr
```

To handle this series alone, add `--series esp_hosted_mcu`; to revert it, pass
`revert`:

```sh
python zephyr-suniv-examples/patches/apply.py zephyr revert --series esp_hosted_mcu
```

The runner stages what it applies, so `git status` in the checkout shows the
patched files.
