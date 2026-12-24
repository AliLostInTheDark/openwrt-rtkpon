#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Extract the HG325AX30 Wi-Fi AP firmware and tables.

The tables come from a dump of the stock "ubi_device" partition (mtd4), the AP
firmware from the hal*_fw.c sources of a GPL release.
"""

import argparse
import os
import re
import shutil
import struct
import subprocess

PEB = 0x20000
LAYOUT_VOL = 0x7fffefff
VTBL_RECORD = 172
ROOTFS_VOL = "ubi_r0"

KO = "lib/modules/5.10.70/kernel/drivers/net/wireless/realtek/g6_wifi_driver/rtk_wifi6.ko"
# output: array in the hal*_fw.c sources
BLOBS = {
    "rtl8852ce/rtw8852c_u2_ap.bin": "array_8852c_u2_ap",
    "rtl8192xbe/rtw8192xb_u1_ap.bin": "array_8192xb_u1_ap",
    "rtl8192xbe/rtw8192xb_u2_ap.bin": "array_8192xb_u2_ap",
}
NCTL = "array_mp_8192xb_nctl_reg"

BASE = ["PHY_REG", "PHY_REG_GAIN", "RadioA", "RadioB"]
FEM = BASE + ["TXPWR_ByRate", "TXPWR_LMT", "TXPWR_LMT_RU"]
# output: stock file below etc/conf
TABLES = {f"rtl8852ce/RFE54/{n}.txt": f"rtl8852ce/RFE54/{n}.txt" for n in BASE}
TABLES.update({f"rtl8852ce/RFE54/RTK66587_BPF/{n}.txt":
               f"rtl8852ce/RFE54/RTK66587_BPF/{n}.txt" for n in BASE})
TABLES.update({f"rtl8852ce/RFE54/{n}.txt": f"rtl8852ce/RFE54/RTK66587_BPF/{n}.txt"
               for n in FEM[4:]})
TABLES.update({f"rtl8192xbe/RFE54/{n}.txt": f"rtl8192xbe/RFE54/{n}.txt" for n in BASE})
TABLES.update({f"rtl8192xbe/RFE54/RTK66287/{n}.txt":
               f"rtl8192xbe/RFE54/RTK66287/{n}.txt"
               for n in FEM + ["TXPWR_TrackTSSI"]})


def read_volume(dump, name):
    """Return the contents of a UBI volume, newest copy of each block."""
    blocks = {}
    with open(dump, "rb") as f:
        while len(peb := f.read(PEB)) == PEB:
            if peb[:4] != b"UBI#":
                continue
            vid_off, data_off = struct.unpack_from(">II", peb, 16)
            if peb[vid_off:vid_off + 4] != b"UBI!":
                continue
            vol, lnum = struct.unpack_from(">II", peb, vid_off + 8)
            sqnum = struct.unpack_from(">Q", peb, vid_off + 40)[0]
            if sqnum >= blocks.get((vol, lnum), (0,))[0]:
                blocks[vol, lnum] = (sqnum, peb[data_off:])

    table = blocks[LAYOUT_VOL, 0][1]
    for vol in range(128):
        record = table[vol * VTBL_RECORD:(vol + 1) * VTBL_RECORD]
        length = struct.unpack_from(">H", record, 14)[0]
        if record[16:16 + length] == name.encode():
            lnums = sorted(l for v, l in blocks if v == vol)
            return b"".join(blocks[vol, l][1] for l in lnums)
    raise SystemExit(f"{dump}: no UBI volume {name}")


def elf_objects(path):
    """Map symbol names of an ELF64 object to their initial contents."""
    with open(path, "rb") as f:
        elf = f.read()
    shoff = struct.unpack_from("<Q", elf, 0x28)[0]
    entsize, count = struct.unpack_from("<HH", elf, 0x3a)
    sections = [struct.unpack_from("<IIQQQQIIQQ", elf, shoff + i * entsize)
                for i in range(count)]
    symtab = next(s for s in sections if s[1] == 2)
    strings = sections[symtab[6]][4]
    objects = {}
    for off in range(symtab[4], symtab[4] + symtab[5], 24):
        name, _, _, shndx, value, size = struct.unpack_from("<IBBHQQ", elf, off)
        if size and 0 < shndx < count:
            start = sections[shndx][4] + value
            end = elf.index(b"\0", strings + name)
            objects[elf[strings + name:end].decode()] = elf[start:start + size]
    return objects


def c_array(source, name):
    """Return the initializer of a u8 array in a C source."""
    match = re.search(rb"u8 %s\w*\[\]\s*=\s*\{([^}]*)\}" % name.encode(), source)
    if not match:
        raise SystemExit(f"no array {name} in the hal sources")
    return bytes(int(x, 16) for x in re.findall(rb"0x([0-9A-Fa-f]{1,2})", match[1]))


def write(out, name, data):
    path = os.path.join(out, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("dump")
    parser.add_argument("outdir")
    parser.add_argument("hal", nargs="+", help="hal*_fw.c sources")
    parser.add_argument("--unsquashfs", default="unsquashfs")
    args = parser.parse_args()

    image = os.path.join(args.outdir, "stock.squashfs")
    root = os.path.join(args.outdir, "stock-root")
    write(args.outdir, "stock.squashfs", read_volume(args.dump, ROOTFS_VOL))
    shutil.rmtree(root, ignore_errors=True)
    subprocess.run([args.unsquashfs, "-n", "-d", root, image, KO, "etc/conf"],
                   check=True, stdout=subprocess.DEVNULL)

    for name, stock in TABLES.items():
        with open(os.path.join(root, "etc/conf", stock), "rb") as f:
            write(args.outdir, name, f.read())

    objects = elf_objects(os.path.join(root, KO))
    words = struct.unpack(f"<{len(objects[NCTL]) // 4}I", objects[NCTL])
    write(args.outdir, "rtl8192xbe/NCTL.txt",
          "".join(f"0x{a:04X}\t0x{v:08X}\n"
                  for a, v in zip(words[::2], words[1::2])).encode())

    shutil.rmtree(root)
    os.remove(image)

    sources = b""
    for path in args.hal:
        with open(path, "rb") as f:
            sources += f.read()
    for name, symbol in BLOBS.items():
        write(args.outdir, name, c_array(sources, symbol))


if __name__ == "__main__":
    main()
