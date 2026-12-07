# littlefs

SPI NOR 上的 LittleFS 示例：`FILE_SYSTEM` + `FILE_SYSTEM_LITTLEFS` +
`fs` shell。

## 构建

```sh
west build -p always -b mangopi_r3/f1c200s \
    -d zephyr-suniv-examples/build/littlefs \
    zephyr-suniv-examples/applications/littlefs
```

## 命令

```text
fs mount littlefs /lfs
fs statvfs /lfs
fs ls /lfs
fs write /lfs/hello 68 65 6c 6c 6f 2d 66 31 63 32 30 30 73
fs cat /lfs/hello
fs read /lfs/hello 32
kernel reboot cold
fel
```

分区：

| 区域 | 用途 |
| --- | --- |
| `0x000000`–`0x00ffff` | bootloader |
| `0x100000`–`0x8fffff` | application image |
| `0x900000`–`0xffffff` | `storage_partition`（7 MiB），LittleFS |

## 说明

- `fs write` 的数据参数是十六进制字节；上面的 `hello-f1c200s` 对应
  `68 65 6c 6c 6f 2d 66 31 63 32 30 30 73`。
- `fs mount littlefs /lfs` 对空白或损坏的卷会自动格式化；Zephyr 4.5 的
  `fs` shell 没有 `mkfs` / `unmount`。
- 单条 `fs write` 受 `CONFIG_SHELL_CMD_BUFF_SIZE=256` 限制，实际一次约
  70–80 字节；更大的文件用 `fs write <path> -o <offset> <data...>` 分段写。
