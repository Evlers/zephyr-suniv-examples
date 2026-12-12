# esp-hosted

本示例支持 Evlers Reel（F1C100s）、MangoPi R3（F1C200s）和 Lichee Nano
（F1C100s），通过 SPI1 连接运行 esp-hosted-mcu 固件的 ESP32-C3/C5/C6
协处理器。Evlers Reel 是板载 ESP32-C3FN4；另外两块板用杜邦线接 ESP 模组。

应用使用 Zephyr 自带的 Wi-Fi shell（`CONFIG_NET_L2_WIFI_SHELL`）提供
`wifi scan` / `wifi connect` / `wifi status` / `wifi ps` 命令；连接成功后
由驱动自动启动 DHCPv4。

驱动形态与上游保持一致：

| 驱动 | 路径 | 作用 |
| --- | --- | --- |
| transport core | `drivers/misc/esp_hosted_mcu` | SPI/SDIO 链路、帧复用、RPC |
| Wi-Fi | `drivers/wifi/esp_hosted_mcu` | `espressif,esp-hosted-mcu-wifi` netif |
| Bluetooth HCI | `drivers/bluetooth/hci/hci_esp_hosted_mcu.c` | `espressif,esp-hosted-mcu-bt-hci` |

F1C100s 只有一个 `mmc0` 且已被 TF 卡占用，SDIO 不可用，因此固定使用 SPI1。
设备树写法参考 `boards/espressif/esp32p4_function_ev_board` 的 hpcore 节点。

## 板级支持

所有板都用 SPI1、mode 3、25 MHz，并启用 SPI1 RX/TX DMA。Evlers Reel 走
PA1/PA2/PA3（mux 6），MangoPi R3 与 Lichee Nano 走 PE8/PE9/PE10
（MOSI/CLK/MISO，mux 4）。

| 板 | overlay | SPI1（CLK/MOSI/MISO） | CS | DATA_READY | HANDSHAKE | RESET | 协处理器 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Evlers Reel | `boards/evlers_reel_f1c100s.overlay` | PA2/PA1/PA3（mux 6） | PA0（原生） | PE0 | PE1 | PE2 | ESP32-C3 |
| MangoPi R3 | `boards/mangopi_r3_f1c200s.overlay` | PE9/PE8/PE10（mux 4） | PE7（GPIO） | PE5 | PE6 | PE4 | ESP32-C6/C5 |
| Lichee Nano | `boards/lichee_nano_f1c100s.overlay` | PE9/PE8/PE10（mux 4） | PE7（GPIO） | PE4 | PE5 | PE3 | ESP32-C3 |

- Lichee Nano 的 overlay 文件名必须是 `lichee_nano_f1c100s.overlay`；
  MangoPi R3 / Lichee Nano 的片选都是 PE.7 GPIO。
- PE.8/PE.9/PE.10 的 CSI/UART2 功能和 PE.3–PE.5 的 RGB888 组在示例中不
  启用；启用显示会和 SPI1 控制线冲突。
- SPI1 的 RX/TX DMA 由板级 overlay 显式启用（NDMA 2/3，与音频 codec
  相同）；本示例关闭音频。SoC 节点默认走 PIO，需要音频 + Wi-Fi 同时
  运行的镜像不要启用 SPI1 DMA。

## 依赖

transport core 会 `select NANOPB`，工作区 manifest 必须包含
`zephyrproject-rtos/nanopb`（`modules/lib/nanopb`），否则 CMake 配置阶段
直接失败。Wi-Fi 协议栈还需要 Zephyr 的 `mbedtls` 和 `tf-psa-crypto`
模块，工作区 manifest 已固定这三个 project。nanopb 代码生成还需要
Python 的 `grpcio-tools` / `protobuf`。

协处理器需要单独烧录 esp-hosted-mcu 的 `eh_cp_wifi_sta` 固件。

## 协处理器固件

### 版本要求

Zephyr 4.5 的主机驱动按 `CONFIG_ESP_HOSTED_MCU_FW_VERSION_MAJOR`（默认
**3**）检查协处理器固件。主版本不一致时驱动只告警，但 RPC/协议握手会失败，
所以必须使用 **3.x** 固件。本示例使用 **esp_hosted 3.1.0**。

### 按上游 tag 编译

要求 ESP-IDF 5.5 或更新版本。按 v3.1.0 tag 拉取并构建
`examples/wifi/sta/cp`：

```sh
git clone --recurse-submodules --branch v3.1.0 \
    https://github.com/espressif/esp-hosted-mcu.git esp_hosted
cd esp_hosted/examples/wifi/sta/cp
idf.py set-target esp32c3    # C6 用 esp32c6，C5 用 esp32c5
idf.py menuconfig
idf.py build
```

`idf.py menuconfig` 中配置：

```text
Component config
└── ESP-Hosted
     └── Configure coprocessor
          ├── CP transport
          │    ├── Communication bus = SPI Full Duplex
          │    └── SPI Configuration
          │         ├── Slave SPI mode = Slave SPI mode 3
          │         ├── SPI controller to use = FSPI/HSPI
          │         ├── SPI GPIO Configuration
          │         │    ├── Slave GPIO pin for Host MOSI = ...
          │         │    ├── Slave GPIO pin for Host MISO = ...
          │         │    ├── Slave GPIO pin for Host CLK = ...
          │         │    ├── Slave GPIO pin for Host CS = ...
          │         │    ├── Slave GPIO pin for handshake = ...
          │         │    ├── Slave GPIO pin for data ready interrupt = ...
          │         │    └── Slave GPIO pin to reset itself = -1
          │         ├── Deassert Handshake when SPI CS is deasserted = y
          │         └── Enable SPI payload checksum = y
          └── CP core
               └── Core: Task & Queue Config
                    └── Transport Priority Queue Configuration
                         ├── Enable TX priority queues = n
                         └── ESP to Host transport queue size = 32
```

- GPIO 是 **ESP 侧** 引脚，按实际接线填；`-1` 表示复位/EN 由主机控制。
- SPI 从机时钟由主机提供，协处理器没有独立频率配置。
- A-MPDU 编进固件，主机运行时用 `CONFIG_WIFI_ESP_HOSTED_MCU_AMPDU_*`
  选择；本示例默认关闭。

> 目录名用 `esp_hosted`：示例通过 `override_path` 指向仓库根，组件名必须
> 和目录匹配。换目录名后删掉 `dependencies.lock`、`build`、`sdkconfig`
> 再 `idf.py set-target`。复制到仓库外时，把 `main/idf_component.yml` 的
> 版本改成 `3.1.0`，从 registry 拉取。

产物为 `build/eh_cp_wifi_sta.bin`；`idf.py merge-bin` 生成
`build/merged-binary.bin`，可复制为 `eh_cp_wifi_sta_full.bin`。

### 烧录

以下以 Evlers Reel 的 ESP32-C3（4 MB flash）为例；其他模组用
`idf.py -p <ESP串口> flash`。

```sh
python -m esptool --chip esp32c3 -b 460800 \
    --before default_reset --after hard_reset \
    write_flash --flash_mode dio --flash_size 4MB --flash_freq 80m \
    0x0 bootloader.bin \
    0x8000 partition-table.bin \
    0xd000 ota_data_initial.bin \
    0x10000 eh_cp_wifi_sta.bin
```

合并镜像可一次写入 0x0：

```sh
python -m esptool --chip esp32c3 -b 460800 \
    --before default_reset --after hard_reset \
    write_flash --flash_mode dio --flash_size 4MB --flash_freq 80m \
    0x0 eh_cp_wifi_sta_full.bin
```

C5 的 bootloader 在 **0x2000**，合并镜像仍写 0x0；用
`--chip esp32c5 --no-stub`，不要套用 C3 的分段偏移。

烧录后确认主机 `device list` 中 Wi-Fi netif 为 ready，`wifi scan` 能返回
AP；RPC 握手失败或扫描超时通常说明烧的是其他引脚/型号的预编译固件。

### 蓝牙（BLE）

同一个 `examples/wifi/sta/cp` 工程可以同时编入 Wi-Fi 和 BLE 控制器。
协处理器侧：

```text
Component config
└── ESP-Hosted
     └── Configure coprocessor
          ├── CP core
          │    └── Enable Bluetooth on coprocessor = y
          └── Features
               └── Bluetooth = y
                    └── BT HCI transport
                         └── HCI over VHCI (SPI/SDIO/SPI-HD) = y
Component config
└── Bluetooth
     ├── Bluetooth = y
     └── Controller only = y
```

```text
CONFIG_ESP_HOSTED_CP_FEAT_BT=y
CONFIG_ESP_HOSTED_CP_BT_ENABLED=y
CONFIG_ESP_HOSTED_CP_FEAT_BT_HCI_VHCI=y
CONFIG_BT_ENABLED=y
CONFIG_BT_CONTROLLER_ONLY=y
CONFIG_BT_LE_HCI_INTERFACE_USE_RAM=y
```

主机侧打开 BT 协议栈，并在 overlay 中启用 `bt-hci` 子节点、设置
`zephyr,bt-hci` chosen：

```text
CONFIG_BT=y
CONFIG_BT_HCI=y
CONFIG_BT_SHELL=y
CONFIG_BT_PERIPHERAL=y
CONFIG_BT_CENTRAL=y
```

```dts
&esp_hosted_mcu_hci {
        status = "okay";
};

/ {
        chosen {
                zephyr,bt-hci = &esp_hosted_mcu_hci;
        };
};
```

```text
bt init
bt scan on
bt scan off
bt advertise on
bt advertise off
```

## 不同协处理器

| 板 | 协处理器 | CP 固件 | 说明 |
| --- | --- | --- | --- |
| Evlers Reel / Lichee Nano | ESP32-C3 | `idf.py set-target esp32c3` | Wi-Fi 4，2.4 GHz；A-MSDU、HE-TB、HE-SIG-B dump 不生效 |
| MangoPi R3 | ESP32-C6 | `idf.py set-target esp32c6` | Wi-Fi 6/HE，2.4 GHz；无 5 GHz |
| MangoPi R3 + C5 | ESP32-C5 | `idf.py set-target esp32c5` | 双频 2.4/5 GHz，Wi-Fi 6/HE |

- 主机 overlay 只描述 SoC 侧 SPI1 + 四根 GPIO；ESP 侧引脚由 CP 固件的
  `CONFIG_EH_TRANSPORT_CP_SPI_HSPI_GPIO_*` 等配置决定。
- C3/C5/C6 的 CP 固件不能互换；C5 是双频，C6 是 2.4 GHz Wi-Fi 6，要分别
  用对应 target 构建。
- C5 的 5 GHz 由运行期 `esp_wifi_set_band_mode()` 控制；主机用
  `CONFIG_WIFI_ESP_HOSTED_MCU_BAND_MODE_{AUTO,2G,5G}` 下发。

## 5 GHz 配置（ESP32-C5）

1. **CP 固件**：`idf.py set-target esp32c5`，按模组引脚改
   `CONFIG_EH_TRANSPORT_CP_SPI_HSPI_GPIO_*`、`..._GPIO_HANDSHAKE`、
   `..._GPIO_DATA_READY`。Waveshare ESP32-C5-WIFI6-KIT 上 **IO6 是
   BAT_ADC**（R39 0R 接电池分压），不能作 SPI CLK；使用
   CLK=0 / MOSI=7 / MISO=2 / CS=10 / HS=8 / DR=9 / RESET=-1。C5 原生
   SPI2 数据脚是 IO7/IO2，IO5/IO4 会让帧错位。
2. **接线**：

   | 信号 | MangoPi R3 | C5 |
   | --- | --- | --- |
   | CLK | PE9 | IO0 |
   | MOSI | PE8 | IO7 |
   | MISO | PE10 | IO2 |
   | CS | PE7 | IO10 |
   | HANDSHAKE | PE6 | IO8 |
   | DATA_READY | PE5 | IO9 |
   | RESET | PE4 | EN/RST |
   | GND | GND | GND |

3. **Kconfig**：只看 5 GHz 时设
   `CONFIG_WIFI_ESP_HOSTED_MCU_BAND_MODE_5G=y`；双频用默认
   `CONFIG_WIFI_ESP_HOSTED_MCU_BAND_MODE_AUTO=y`。C5 双频扫描需要更长的
   超时，设置 `CONFIG_ESP_HOSTED_MCU_RPC_TIMEOUT_MS=30000`、
   `CONFIG_ESP_HOSTED_MCU_SCAN_TIMEOUT_MS=40000`。
4. **验证**：`wifi scan` 中 5 GHz AP 的 channel 应在 36–165；连上后
   `wifi status` 的 Channel 应 >14，Band 显示 5 GHz。

## 配置

```text
CONFIG_NETWORKING=y
CONFIG_WIFI=y
CONFIG_NET_L2_WIFI_MGMT=y
CONFIG_WIFI_ESP_HOSTED_MCU=y
CONFIG_NET_DHCPV4=y
CONFIG_SHELL=y
CONFIG_NET_L2_WIFI_SHELL=y
CONFIG_SPI=y
CONFIG_SPI_SUNIV=y
CONFIG_DMA=y
CONFIG_SPI_SUNIV_DMA=y
CONFIG_ESP_HOSTED_MCU_INIT_PRIORITY=60
CONFIG_WIFI_STA_AUTO_DHCPV4=y
CONFIG_WIFI_ESP_HOSTED_MCU_BAND_MODE_AUTO=y
CONFIG_WIFI_ESP_HOSTED_MCU_AMPDU_RX=n
CONFIG_WIFI_ESP_HOSTED_MCU_AMPDU_TX=n
CONFIG_TEST_RANDOM_GENERATOR=y
CONFIG_NET_SHELL=y
CONFIG_NET_ZPERF=y
CONFIG_NET_ZPERF_SERVER=y
CONFIG_NET_TCP=y
CONFIG_ZVFS_POLL_MAX=9
CONFIG_WATCHDOG=y
```

- `CONFIG_SPI_SUNIV=y` 必须显式打开：板级 defconfig 默认关闭。
- `CONFIG_DMA` / `CONFIG_SPI_SUNIV_DMA`：SPI1 使用 NDMA 2/3、DRQ 5。
- `CONFIG_ESP_HOSTED_MCU_INIT_PRIORITY=60`：晚于 SPI1 控制器（50）。
- `CONFIG_WIFI_STA_AUTO_DHCPV4=y`：连接成功后自动启动 DHCPv4；地址用
  `net ipv4` 查看。
- `CONFIG_NET_L2_WIFI_SHELL=y`：使用 Zephyr 自带 Wi-Fi shell。
- `CONFIG_TEST_RANDOM_GENERATOR=y`：本 SoC 没有 entropy 驱动；WPA
  加解密在协处理器里，该随机源不在密钥路径。

常用可调项：

| 选项 | 默认 | 说明 |
| --- | --- | --- |
| `CONFIG_ESP_HOSTED_MCU_SPI_RX_QUEUE_DEPTH` | 8 | SPI 接收队列深度（帧，每帧 1600 字节） |
| `CONFIG_ESP_HOSTED_MCU_RESET_PULSE_MS` | 50 | 复位低脉冲宽度 |
| `CONFIG_ESP_HOSTED_MCU_RPC_TIMEOUT_MS` | 5000 | RPC 响应超时；C5 双频扫描设 30000 |
| `CONFIG_ESP_HOSTED_MCU_SCAN_TIMEOUT_MS` | 10000 | 扫描完成超时；C5 双频扫描设 40000 |
| `CONFIG_WIFI_ESP_HOSTED_MCU_AP_STA_MODE` | n | 打开后注册 soft-AP 接口 |
| `CONFIG_WIFI_ESP_HOSTED_MCU_BAND_MODE_AUTO` | y | 2.4G + 5G；另有 `_2G` / `_5G` |
| `CONFIG_WIFI_ESP_HOSTED_MCU_AMPDU_RX` | n（本示例） | RX A-MPDU，默认关闭 |
| `CONFIG_WIFI_ESP_HOSTED_MCU_AMPDU_TX` | n（本示例） | TX A-MPDU，默认关闭 |

Wi-Fi 初始化字段由 `zephyr-suniv-examples/patches/esp_hosted_mcu` 补丁暴露；C3 上
A-MSDU、HE-TB、HE-SIG-B dump 不生效，`wifi_task_core_id` 只能为 0。

## 构建

首次构建前先应用 Zephyr 补丁系列（工作区根目录）：

```sh
python zephyr-suniv-examples/patches/apply.py zephyr
```

详见 [`../../patches/esp_hosted_mcu/README.md`](../../patches/esp_hosted_mcu/README.md)。

在工作区根目录执行。

```sh
# Evlers Reel
west build -b evlers_reel/f1c100s -d build/esp-hosted \
    zephyr-suniv-examples/applications/esp-hosted

# MangoPi R3
west build -b mangopi_r3/f1c200s -d build/esp-hosted_mangopi_r3 \
    zephyr-suniv-examples/applications/esp-hosted

# Lichee Nano
west build -b lichee_nano/f1c100s -d build/esp-hosted_lichee_nano \
    zephyr-suniv-examples/applications/esp-hosted
```

修改 overlay 或 Kconfig 后加 `-p always` 重新生成。

## 运行

镜像按工作区的 FEL RAM 运行流程加载（`xfel ddr` → `xfel write` → 先武装
wdt0 → `xfel exec`），或打包成 container 写入 SPI NOR。串口控制台为 UART2
（PE7/PE8，115200 8N1）。

`wifi connect` 使用选项式参数：`wifi connect -s "<ssid>" -p "<psk>" -k 1`
（`1` 为 WPA2-PSK，`0` 为开放网络）。只给 `-p` 不给 `-k` 时 shell 会告警
并按开放网络处理。`wifi status` 不打印 IPv4；DHCP 由驱动自动启动，用
`net ipv4` 查看租约。

## 验证步骤

1. `device list` 中 `esp-hosted-mcu@0` 和 Wi-Fi netif 为 ready。
2. `wifi scan` 列出 SSID、RSSI、信道和安全类型；没有结果时检查 handshake
   电平和协处理器固件。
3. `wifi connect -s "<ssid>" -p "<psk>" -k 1`，成功后自动 DHCP。
4. `wifi ps off`、`net ipv4`、`wifi status` 查看地址和链路状态。
5. `net ping <gateway>`、`net ping 8.8.8.8` 检查连通性。

## 吞吐测试（zperf/iperf）

应用内置 zperf（默认 iperf2；iPerf3 需 `CONFIG_NET_ZPERF_IPERF3=y`）。
PC 和板子接同一 AP，`<PC_IP>` 为 PC 地址。

PC 作为服务器：

```sh
iperf -s -u -p 5001       # UDP
iperf -s -p 5001          # TCP
```

板上上传：

```text
zperf udp upload <PC_IP> 5001 10 1K 0
zperf tcp upload <PC_IP> 5001 10 1K
```

板上作为服务器：

```text
zperf udp download 5001
zperf tcp download 5001
# PC: iperf -c 192.168.0.101 -u -p 5001 -t 10
```

`1K` 是包长，最后的 `0` 表示不限速。测试前确认 `net ipv4` 已有地址，
并执行过 `wifi ps off`。iPerf3 使用 5201 端口。

## 已知限制

- **吞吐**：25 MHz + SPI1 DMA 下，瓶颈是主机网络栈/CPU 和协处理器缓冲，
  而不是 SPI 时钟。
- **UART 传输未实现**：上游 transport core 只提供 SPI 和 SDIO；本板 SDIO
  不可用，只能走 SPI。
- **ESP32-H2 没有 Wi-Fi**：H2 只有 802.15.4/BLE，不能作为 Wi-Fi 协处理器。
- **Bluetooth 需要 no-flow-control quirk**：binding 默认
  `bt-hci-quirks = ["no-flow-control"]`；启用还需要 `CONFIG_BT`、
  `CONFIG_BT_HCI` 和 `zephyr,bt-hci` chosen 节点。
- **A-MPDU 会间歇丢包**：本示例默认关闭 TX/RX A-MPDU；CP 固件仍编入
  A-MPDU 能力，由主机运行期选择。
- **PSRAM 带宽影响吞吐**：带 PSRAM 的协处理器把网络缓冲放在 PSRAM 时，
  SPI 吞吐受 PSRAM 带宽和 esp-hosted 队列深度限制。
- 传输帧固定 1600 字节，SPI 模式 3；帧内 CS 必须保持有效，应用层不要插入
  其他 SPI1 事务。
- 本示例不做 Wi-Fi 重连或 AP 模式；省电用 `wifi ps off` 关闭。
