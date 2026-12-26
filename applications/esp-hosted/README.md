# esp-hosted

通过 SPI1 连接运行 esp-hosted-mcu 的 ESP32-C3/C5/C6，用 Zephyr Shell 扫描和连接 Wi-Fi。
Reel 板载 ESP32-C3FN4，R3 和 Nano 需外接模组并共地。若已烧录匹配的协处理器固件，
可直接从[构建 Zephyr 应用](#构建-zephyr-应用)开始。

## 代码结构

- [src/main.c](src/main.c) 检查 Wi-Fi 设备并启动网络接口。`wifi` 和 `net` 命令由 Zephyr 提供。
- [prj.conf](prj.conf) 选择 Wi-Fi、DHCP 和 Shell 功能。[boards/](boards/) 配置 SPI1、握手引脚和 HCI 节点。

在 Zephyr 源码中，`drivers/misc/esp_hosted_mcu/` 负责 SPI 传输和 RPC，
`drivers/wifi/esp_hosted_mcu/` 提供 Wi-Fi 网络接口，
`drivers/bluetooth/hci/hci_esp_hosted_mcu.c` 将蓝牙 HCI 接到同一条链路。

## 接线

三块板均使用 SPI1，模式 3，25 MHz。

| 板 | overlay | SPI1（CLK/MOSI/MISO） | CS | DATA_READY | HANDSHAKE | RESET | 协处理器 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Evlers Reel | `boards/evlers_reel_f1c100s.overlay` | PA2/PA1/PA3（mux 6） | PA0（原生） | PE0 | PE1 | PE2 | ESP32-C3 |
| MangoPi R3 | `boards/mangopi_r3_f1c200s.overlay` | PE9/PE8/PE10（mux 4） | PE7（GPIO） | PE5 | PE6 | PE4 | ESP32-C6/C5 |
| Lichee Nano | `boards/lichee_nano_f1c100s.overlay` | PE9/PE8/PE10（mux 4） | PE7（GPIO） | PE4 | PE5 | PE3 | ESP32-C3 |

- R3 和 Nano 的 SPI1 引脚与 CSI、UART2 或部分 LCD 路由复用，使用前确认无冲突。
- SPI1 DMA 和内部音频 codec 共用 NDMA 2/3。需要同时播放音频时关闭 SPI1 DMA。
- C3、C6 仅支持 2.4 GHz。C5 支持 2.4/5 GHz。不同型号的协处理器固件不能互换。

## 协处理器固件

Zephyr 4.5 主机端要求 esp-hosted-mcu 3.x。以下以 ESP-IDF 5.5 和 v3.1.0 为例。
保留克隆目录名 `esp_hosted`，示例的 `override_path` 依赖该名称。

```sh
git clone --recurse-submodules --branch v3.1.0 \
    https://github.com/espressif/esp-hosted-mcu.git esp_hosted
cd esp_hosted/examples/wifi/sta/cp
idf.py set-target esp32c3    # C6 用 esp32c6，C5 用 esp32c5
idf.py menuconfig
```

### SPI 和传输队列

以下 GPIO 数值适用于 **Reel 板载 ESP32-C3**。外接模组请按 **ESP 侧** 接线修改，
R3 搭配 C5 时用[下表](#r3-搭配-esp32-c5)的引脚。复位由主机控制 EN，保持 `-1`。

```text
Component config
└── ESP-Hosted
    └── Configure coprocessor
        ├── CP transport
        │   ├── Communication bus = SPI Full Duplex
        │   └── SPI Configuration
        │       ├── Slave SPI mode = Slave SPI mode 3
        │       ├── SPI controller to use = FSPI/HSPI
        │       ├── SPI GPIO Configuration
        │       │   ├── Slave GPIO pin for Host MOSI = 7
        │       │   ├── Slave GPIO pin for Host MISO = 2
        │       │   ├── Slave GPIO pin for Host CLK = 6
        │       │   ├── Slave GPIO pin for Host CS = 10
        │       │   ├── Slave GPIO pin for handshake = 3
        │       │   ├── Slave GPIO pin for data ready interrupt = 4
        │       │   └── Slave GPIO pin to reset itself = -1
        │       ├── Deassert Handshake when SPI CS is deasserted = y
        │       └── Enable SPI payload checksum = y
        └── CP core
            └── Core: Task & Queue Config
                └── Transport Priority Queue Configuration
                    ├── Enable TX priority queues = n
                    └── ESP to Host transport queue size = 32
```

先关闭 TX 优先级队列，才会出现队列长度选项。SPI 时钟由主机提供。

### 可选：协处理器蓝牙

只用 Wi-Fi 可跳到[构建与烧录](#构建与烧录)。需要 BLE 时，先在 ESP-IDF 中启用蓝牙控制器，
将 `Host` 设为 `Disabled`，让 Zephyr 运行蓝牙主机协议栈。再打开 ESP-Hosted 的蓝牙功能。

```text
Component config
├── Bluetooth
│   ├── Bluetooth = y
│   ├── Host = Disabled
│   ├── Controller = Enabled
│   └── Controller Options
│       ├── HCI mode = VHCI                 (C3)
│       └── HCI Config → HCI mode = VHCI    (C5 / C6)
└── ESP-Hosted
    └── Configure coprocessor
        ├── CP core
        │   └── Core: Debug & Misc
        │       └── Enable Bluetooth on coprocessor = y
        └── Features
            └── Bluetooth = y
                ├── Auto-initialise Bluetooth at boot = y
                └── BT HCI transport
                    └── HCI over VHCI (SPI/SDIO/SPI-HD) = y
```

若看不到 `Enable Bluetooth on coprocessor`，检查 ESP 端是否仍选了 Bluedroid 或 NimBLE。
打开该开关后才能选择 `BT HCI transport`。若看不到蓝牙自动初始化选项，检查 `CP core` 中的
`Auto-initialize all features at boot (master config)` 是否开启。保存后可在 `sdkconfig` 中核对以下配置。

```text
CONFIG_BT_ENABLED=y
CONFIG_BT_CONTROLLER_ONLY=y
CONFIG_ESP_HOSTED_CP_BT_ENABLED=y
CONFIG_ESP_HOSTED_CP_FEAT_BT=y
CONFIG_ESP_HOSTED_CP_FEAT_BT_HCI_VHCI=y
CONFIG_ESP_HOSTED_CP_FEAT_BT_READY=y
```

VHCI 在 C3 上对应 `CONFIG_BT_CTRL_HCI_MODE_VHCI=y`，在 C5/C6 上对应
`CONFIG_BT_LE_HCI_INTERFACE_USE_RAM=y`。烧录后还需[启用 Zephyr 蓝牙](#启用-zephyr-蓝牙)。

### 构建与烧录

保存 `menuconfig` 后，在协处理器工程目录执行 `idf.py build`，再用
`idf.py -p <ESP串口> flash` 烧录。需要合并镜像时执行 `idf.py merge-bin`。

C5 的 bootloader 偏移为 `0x2000`，合并镜像仍写入 `0x0`。用 esptool 烧录 C5 时加
`--chip esp32c5 --no-stub`，不要套用 C3 的分段偏移。

### R3 搭配 ESP32-C5

Waveshare ESP32-C5-WIFI6-KIT 的 IO6 接电池分压，不能用作 CLK。
请按下表使用 IO7/IO2 传输数据，避免帧错位。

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

双频用 `CONFIG_WIFI_ESP_HOSTED_MCU_BAND_MODE_AUTO=y`，只用 5 GHz 时改为
`CONFIG_WIFI_ESP_HOSTED_MCU_BAND_MODE_5G=y`。双频扫描时间较长，建议设置
`CONFIG_ESP_HOSTED_MCU_RPC_TIMEOUT_MS=30000` 和 `CONFIG_ESP_HOSTED_MCU_SCAN_TIMEOUT_MS=40000`。

## 构建 Zephyr 应用

需要 nanopb、mbedtls、tf-psa-crypto 模块，以及 Python 的 grpcio-tools 和 protobuf。
首次构建前在工作区根目录应用[主机驱动补丁](../../patches/esp_hosted_mcu/README.zh-CN.md)。

```sh
python zephyr-suniv-examples/patches/apply.py zephyr
```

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

## 连接 Wi-Fi

```text
wifi scan
wifi connect -s "<ssid>" -p "<psk>" -k 1
wifi status
net ipv4
net ping <gateway>
```

- WPA2-PSK 需显式指定 `-k 1`。开放网络使用 `-k 0` 并省略密码。
  连接后自动请求 DHCPv4 地址，用 `net ipv4` 查看。断线后需手动重连。
- 扫描超时时，先用 `device list` 检查设备，再核对固件版本、SPI 引脚和 HANDSHAKE。
  示例默认关闭 TX/RX A-MPDU，以避免间歇丢包。
- 示例启用了 `CONFIG_TEST_RANDOM_GENERATOR`，移植到产品时需配置可靠的随机源。

## 可选功能

### 网络吞吐

电脑与板子连接同一 AP，板端执行 `wifi ps off`。默认使用 iperf2。
选用 UDP 或 TCP，先在电脑端启动对应的服务器。

```sh
iperf -s -u -p 5001       # UDP
iperf -s -p 5001          # TCP
```

在板端运行对应的上传命令，将 `<PC_IP>` 换成电脑的局域网地址。

```text
zperf udp upload <PC_IP> 5001 10 1K 0
zperf tcp upload <PC_IP> 5001 10 1K
```

反向传输时，先在板端运行 `zperf udp download 5001` 或 `zperf tcp download 5001`。
电脑端用 `iperf -c <板端IP> -u -p 5001 -t 10`，TCP 模式省略 `-u`。
使用 iPerf3 时需开启 `CONFIG_NET_ZPERF_IPERF3=y` 并使用端口 5201。

### 启用 Zephyr 蓝牙

先确认 ESP 已烧录[启用蓝牙的协处理器固件](#可选协处理器蓝牙)。在 Zephyr 应用的
[prj.conf](prj.conf) 中加入以下配置。

```text
CONFIG_BT=y
CONFIG_BT_HCI=y
CONFIG_BT_SHELL=y
CONFIG_BT_PERIPHERAL=y
CONFIG_BT_CENTRAL=y
```

在对应板卡的 [overlay](boards/) 中启用 HCI 节点，保留绑定默认的 `no-flow-control`。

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

重新构建并运行 Zephyr 应用后，在板端 Shell 中扫描或广播。

```text
bt init
bt scan on
bt scan off
bt advertise on
bt advertise off
```
