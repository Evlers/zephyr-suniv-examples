# littlefs

在 MangoPi R3 的 SPI NOR 上挂载 LittleFS，用 `fs` 命令读写文件。

**挂载前确认分区内容。** `fs mount littlefs /lfs` 可能格式化空白、损坏或使用其它文件系统的卷。
本例使用 `storage_partition`（`0x900000`–`0xffffff`，7 MiB）。有数据时先备份。

## 构建

```sh
west build -p always -b mangopi_r3/f1c200s \
    -d build/littlefs \
    zephyr-suniv-examples/applications/littlefs
```

## 命令

```text
fs mount littlefs /lfs
fs statvfs /lfs
fs ls /lfs
fs write /lfs/hello 68 65 6c 6c 6f
fs cat /lfs/hello
fs read /lfs/hello 32
```

`fs write` 接收十六进制字节，上例写入 `hello`。命令长度受 `CONFIG_SHELL_CMD_BUFF_SIZE` 限制，
较长数据可用 `fs write <path> -o <offset> <data...>` 分段写入。
