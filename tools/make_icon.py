#!/usr/bin/env python3
"""Generate classic AmigaOS 2.0/3.x 4-color WBTOOL and WBDRAWER .info icons for AmiVNC."""

import struct
import sys

WIDTH = 48
HEIGHT = 34
DEPTH = 2

# Classic AmigaOS 2.0/3.x 4-color palette indices:
# 0 = grey (background), 1 = black, 2 = white, 3 = Workbench blue
NORMAL_ART = [
    "222222222222222222222222222222222222222222222221",
    "200000000000000000000000000000000000000000000011",
    "203333333333333333333333333333333333333333333011",
    "203333333332233322332233322333222223333333333011",
    "203333333332233322332223322332233333333333333011",
    "203333333332233322332222222332233333333333333011",
    "203333333333223223332233222332233333333333333011",
    "203333333333322233332233322333222223333333333011",
    "203333333333333333333333333333333333333333333011",
    "201111111111111111111111111111111111111111111011",
    "200000000000000000000000000000000000000000000011",
    "200111111111111111100000000000000000000000000011",
    "200122222222222222100000000000000000000000000011",
    "200123333333333332100000000111111111111111111011",
    "200123222222223332100000000122222222222222221011",
    "200123200000023332100220000123333333333333321011",
    "200123200000023332102222200123222222223333321011",
    "200123222222223332100022220123200000023333321011",
    "200123333333333332100222200123200000023322321011",
    "200123333332233332100022000123222222223322321011",
    "200122222222222222100000000123333333333333321011",
    "200111111111111111100000000123333333333333321011",
    "200000001111110000000000000122222222222222221011",
    "200000112222221100000000000111111111111111111011",
    "200000111111111100000000000000000111111000000011",
    "200000000001100000000000000000011222222110000011",
    "200000000001111111111111111111111111111110000011",
    "200000000000222222222222222222220000000000000011",
    "200000000000000000000000000000000000000000000011",
    "200111111111111111111111111111111111111111100011",
    "200022222222222222222222222222222222222222200011",
    "200000000000000000000000000000000000000000000011",
    "211111111111111111111111111111111111111111111111",
    "111111111111111111111111111111111111111111111111",
]

# 68040 variant header ("VNC 040" top banner)
ART_040_HEADER = [
    "203322332232233223322233333222332332332223333011",
    "203322332232223223223333332232232332322322333011",
    "203322332232222223223333332232232222322322333011",
    "203332222332232223223333332232233332322322333011",
    "203333223332233223322233333222333332332223333011",
]

DRAWER_W, DRAWER_H = 48, 22
DRAWER_ART = [
    "000000000000000000000000000000000000000000000000",
    "002222222222222222200000000000000000000000000000",
    "023333333333333333310000000000000000000000000000",
    "023333333333333333332222222222222222222222222210",
    "022222222222222222222222222222222222222222222210",
    "020000000000000000000000000000000000000000000110",
    "020333333333333333333333333333333333333333330110",
    "020333333333333333333333333333333333333333330110",
    "020333333333333333333333333333333333333333330110",
    "020333333333333332222222222222333333333333330110",
    "020333333333333332111111111111333333333333330110",
    "020333333333333332100000000021333333333333330110",
    "020333333333333332222222222221333333333333330110",
    "020333333333333333333333333333333333333333330110",
    "020333333333333333333333333333333333333333330110",
    "020333333333333333333333333333333333333333330110",
    "020333333333333333333333333333333333333333330110",
    "020000000000000000000000000000000000000000000110",
    "021111111111111111111111111111111111111111111110",
    "011111111111111111111111111111111111111111111110",
    "000000000000000000000000000000000000000000000000",
    "000000000000000000000000000000000000000000000000",
]


def make_selected(art, w, h):
    remap = {"0": "3", "3": "2", "2": "1", "1": "2"}
    out = []
    for y, row in enumerate(art):
        if y == 0:
            out.append("1" * w)
        elif y == h - 1:
            out.append("2" * w)
        else:
            out.append("".join(remap[c] for c in row))
    return out


def encode_image(art, w, h):
    assert len(art) == h
    words_per_row = (w + 15) // 16
    bytes_per_row = words_per_row * 2
    planes = [bytearray(bytes_per_row * h) for _ in range(DEPTH)]

    for y, row in enumerate(art):
        assert len(row) == w, f"Row {y} width {len(row)} != {w}"
        for x, ch in enumerate(row):
            color = int(ch)
            byte_idx = y * bytes_per_row + (x // 8)
            bit_mask = 0x80 >> (x % 8)
            for p in range(DEPTH):
                if color & (1 << p):
                    planes[p][byte_idx] |= bit_mask

    hdr = struct.pack(">hhhhhIBBI", 0, 0, w, h, DEPTH, 1, 0x03, 0x00, 0)
    return hdr + b"".join(planes)


def build_info(tooltypes, stack_size=32768, is_040=False):
    art = list(NORMAL_ART)
    if is_040:
        art[3:8] = ART_040_HEADER
    disk_obj = struct.pack(
        ">HH"
        "IhhhhHHHIIIIIHI"
        "BBIIIIIII",
        0xE310, 1,
        0, 0, 0, WIDTH, HEIGHT, 0x0006, 0x0003, 0x0001,
        1, 1, 0, 0, 0, 0, 1,
        3, 0, 0,
        1 if tooltypes else 0,
        0x80000000, 0x80000000,
        0, 0, stack_size,
    )
    assert len(disk_obj) == 78

    img_norm = encode_image(art, WIDTH, HEIGHT)
    img_sel = encode_image(make_selected(art, WIDTH, HEIGHT), WIDTH, HEIGHT)

    tt_blob = bytearray()
    if tooltypes:
        tt_blob += struct.pack(">I", (len(tooltypes) + 1) * 4)
        for tt in tooltypes:
            raw = tt.encode("ascii") + b"\x00"
            tt_blob += struct.pack(">I", len(raw)) + raw

    return disk_obj + img_norm + img_sel + bytes(tt_blob)


def build_drawer_info():
    disk_obj = struct.pack(
        ">HH"
        "IhhhhHHHIIIIIHI"
        "BBIIIIIII",
        0xE310, 1,
        0, 0, 0, DRAWER_W, DRAWER_H, 0x0006, 0x0003, 0x0001,
        1, 1, 0, 0, 0, 0, 1,
        2, 0, 0, 0,
        0x80000000, 0x80000000,
        1, 0, 4096,
    )
    assert len(disk_obj) == 78

    old_drawer_data = struct.pack(
        ">hhhhBBIIIIIIIhhhhHii",
        60, 40, 340, 140, 255, 255,
        0, 0x0002107F, 0, 0, 0, 0, 0,
        90, 40, -1, -1, 1,
        0, 0,
    )
    assert len(old_drawer_data) == 56

    img_norm = encode_image(DRAWER_ART, DRAWER_W, DRAWER_H)
    img_sel = encode_image(make_selected(DRAWER_ART, DRAWER_W, DRAWER_H), DRAWER_W, DRAWER_H)
    drawer_data2 = struct.pack(">IH", 0, 0)
    return disk_obj + old_drawer_data + img_norm + img_sel + drawer_data2


def main():
    if len(sys.argv) >= 3 and sys.argv[1] == "--drawer":
        out_path = sys.argv[2]
        data = build_drawer_info()
        with open(out_path, "wb") as f:
            f.write(data)
        print(f"Wrote AmigaOS WBDRAWER icon: {out_path} ({len(data)} bytes)")
        return

    is_040 = False
    args = sys.argv[1:]
    if "--040" in args:
        is_040 = True
        args.remove("--040")

    out_path = args[0] if args else ("AmiVNC.040.info" if is_040 else "AmiVNC.info")
    data = build_info([
        "(HOST=192.168.1.216)",
        "(USER=macuser)",
        "(PORT=5900)",
        "(SCALE=AUTO)",
        "(COLOR=8)",
        "(DITHER=YES)",
        "(SCREEN=NO)",
        "(VIEWONLY=NO)",
        "(SHARED=YES)",
        "(AUTOCONNECT)",
        "DONOTWAIT",
    ], is_040=is_040)
    with open(out_path, "wb") as f:
        f.write(data)
    print(f"Wrote AmigaOS WBTOOL icon: {out_path} ({len(data)} bytes)")


if __name__ == "__main__":
    main()
