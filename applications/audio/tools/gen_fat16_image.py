#!/usr/bin/env python3
# Copyright (c) 2026 Evlers
# SPDX-License-Identifier: Apache-2.0
"""Build a small FAT16 disk image holding WAV files (for DDR FAT bench tests).

Pure standard library: no mkfs.vfat/mtools required.  File names must fit
8.3 (the generator upper-cases and truncates stems to 8 characters).
"""

import argparse
import os
import struct
import sys

SECTOR = 512
RESERVED_SECTORS = 1
NUM_FATS = 2
ROOT_ENTRIES = 512
ROOT_DIR_SECTORS = (ROOT_ENTRIES * 32 + SECTOR - 1) // SECTOR
FAT16_MIN_CLUSTERS = 4085
FAT16_MAX_CLUSTERS = 65524
MEDIA = 0xF8
EOC = 0xFFFF


def name83(path):
    base = os.path.basename(path)
    stem, ext = os.path.splitext(base)
    ext = ext.lstrip(".").upper()
    if not ext:
        raise ValueError(f"{base}: need an extension for 8.3 name")
    stem = "".join(c for c in stem.upper() if c.isalnum() or c in "_-~")
    ext = "".join(c for c in ext if c.isalnum())[:3]
    if not stem or not ext:
        raise ValueError(f"{base}: cannot build 8.3 name")
    return (stem[:8].ljust(8) + ext.ljust(3)).encode("ascii")


def geometry(total_sectors):
    for spc in (1, 2, 4, 8, 16, 32, 64, 128):
        fat_sectors = 1
        while True:
            data = total_sectors - (RESERVED_SECTORS + NUM_FATS * fat_sectors +
                                    ROOT_DIR_SECTORS)
            clusters = data // spc
            need = ((clusters + 2) * 2 + SECTOR - 1) // SECTOR
            if need == fat_sectors:
                break
            fat_sectors = need
        if FAT16_MIN_CLUSTERS <= clusters <= FAT16_MAX_CLUSTERS:
            return spc, fat_sectors, clusters
    raise ValueError(f"{total_sectors} sectors: no valid FAT16 geometry")


def dos_date(year, month, day):
    return ((year - 1980) << 9) | (month << 5) | day


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out", required=True, help="output image path")
    ap.add_argument("--asm", help="optional assembler file with .incbin wrapper")
    ap.add_argument("--symbol", default="ddr_fat_image",
                    help="C symbol prefix for the asm wrapper")
    ap.add_argument("--size-mb", type=int, default=8, help="image size in MiB")
    ap.add_argument("--label", default="DDRFAT", help="volume label (<=11 chars)")
    ap.add_argument("files", nargs="+", help="WAV files to put in the image")
    args = ap.parse_args()

    total_sectors = args.size_mb * 1024 * 1024 // SECTOR
    spc, fat_sectors, clusters = geometry(total_sectors)
    root_off = (RESERVED_SECTORS + NUM_FATS * fat_sectors) * SECTOR
    data_off = root_off + ROOT_DIR_SECTORS * SECTOR
    cluster_bytes = spc * SECTOR
    if clusters > FAT16_MAX_CLUSTERS:
        sys.exit("too many clusters")

    fs = bytearray(total_sectors * SECTOR)

    # Boot sector / BPB
    bs = bytearray(SECTOR)
    bs[0:3] = b"\xeb\x3c\x90"
    bs[3:11] = b"MSWIN4.1"
    struct.pack_into("<HBHBHHBHHHII", bs, 11,
                     SECTOR, spc, RESERVED_SECTORS, NUM_FATS, ROOT_ENTRIES,
                     total_sectors if total_sectors < 65536 else 0, MEDIA,
                     fat_sectors, 63, 255, 0,
                     total_sectors if total_sectors >= 65536 else 0)
    bs[36] = 0x80
    bs[38] = 0x29
    struct.pack_into("<I", bs, 39, 0x12345678)
    bs[43:54] = args.label.upper().encode("ascii")[:11].ljust(11, b" ")
    bs[54:62] = b"FAT16   "
    bs[510:512] = b"\x55\xaa"
    fs[0:SECTOR] = bs

    fat_off = RESERVED_SECTORS * SECTOR
    for i in range(NUM_FATS):
        struct.pack_into("<HH", fs, fat_off + i * fat_sectors * SECTOR,
                         0xFFF8, 0xFFFF)

    date = dos_date(2026, 1, 1)
    entry_idx = 0
    next_cluster = 2
    seen = set()
    used_clusters = 0
    for path in sorted(args.files):
        n83 = name83(path)
        if n83 in seen:
            sys.exit(f"duplicate 8.3 name: {n83!r}")
        seen.add(n83)
        data = open(path, "rb").read()
        nclusters = max(1, (len(data) + cluster_bytes - 1) // cluster_bytes)
        if next_cluster - 2 + nclusters > clusters:
            sys.exit("image too small for the input files; raise --size-mb")
        entry_off = root_off + entry_idx * 32
        first = next_cluster
        entry = bytearray(32)
        entry[0:11] = n83
        entry[11] = 0x20                                  # archive
        struct.pack_into("<H", entry, 14, 0)              # create time
        struct.pack_into("<H", entry, 16, date)           # create date
        struct.pack_into("<H", entry, 18, date)           # access date
        struct.pack_into("<H", entry, 20, 0)              # cluster high
        struct.pack_into("<H", entry, 22, 0)              # write time
        struct.pack_into("<H", entry, 24, date)           # write date
        struct.pack_into("<H", entry, 26, first)          # cluster low
        struct.pack_into("<I", entry, 28, len(data))      # file size
        fs[entry_off:entry_off + 32] = entry
        for i in range(nclusters):
            c = next_cluster + i
            struct.pack_into("<H", fs, fat_off + c * 2,
                             c + 1 if i + 1 < nclusters else EOC)
            struct.pack_into("<H", fs, fat_off + fat_sectors * SECTOR + c * 2,
                             c + 1 if i + 1 < nclusters else EOC)
            src = data[i * cluster_bytes:(i + 1) * cluster_bytes]
            dst = data_off + (c - 2) * cluster_bytes
            fs[dst:dst + len(src)] = src
        used_clusters += nclusters
        next_cluster += nclusters
        entry_idx += 1
        print(f"  {n83.decode():12s} {len(data):8d} bytes  first cluster {first}")

    with open(args.out, "wb") as f:
        f.write(fs)
    print(f"{args.out}: {len(fs)} bytes, FAT16 spc={spc} clusters={clusters} "
          f"(used {used_clusters}), files={entry_idx}")

    if args.asm:
        out_abs = os.path.abspath(args.out)
        with open(args.asm, "w") as a:
            a.write("/* generated by gen_fat16_image.py; do not edit */\n")
            a.write('.section .rodata.ddr_fat, "a"\n')
            a.write(".balign 32\n")
            a.write(f".global {args.symbol}_start\n")
            a.write(f".global {args.symbol}_end\n")
            a.write(f"{args.symbol}_start:\n")
            a.write(f'.incbin "{out_abs}"\n')
            a.write(".balign 4\n")
            a.write(f"{args.symbol}_end:\n")


if __name__ == "__main__":
    main()
