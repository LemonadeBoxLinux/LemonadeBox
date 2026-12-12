#!/usr/bin/env python3
import os
import struct
import sys
import zlib


def write_png(path, width, height, pixel):
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        for x in range(width):
            r, g, b, a = pixel(x, y)
            raw += bytes((r, g, b, a))

    def chunk(tag, data):
        return (
            struct.pack(">I", len(data))
            + tag
            + data
            + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
        )

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    with open(path, "wb") as handle:
        handle.write(png)


def in_round_rect(x, y, x0, y0, x1, y1, radius):
    if x < x0 or x > x1 or y < y0 or y > y1:
        return False
    cx = min(max(x, x0 + radius), x1 - radius)
    cy = min(max(y, y0 + radius), y1 - radius)
    return (x - cx) ** 2 + (y - cy) ** 2 <= radius * radius


def make_progress_box(path):
    width, height = 420, 16

    def pixel(x, y):
        if not in_round_rect(x, y, 0, 0, width - 1, height - 1, 8):
            return (0, 0, 0, 0)
        if x < 2 or x > width - 3 or y < 2 or y > height - 3:
            return (96, 104, 122, 150)
        return (34, 38, 48, 190)

    write_png(path, width, height, pixel)


def make_progress_bar(path):
    width, height = 404, 8

    def pixel(x, y):
        if in_round_rect(x, y, 0, 0, width - 1, height - 1, 4):
            return (252, 214, 40, 255)
        return (0, 0, 0, 0)

    write_png(path, width, height, pixel)


def make_desktop(path, accent, panel):
    width, height = 800, 450

    def pixel(x, y):
        if y < 30 or y > 420 or x < 40 or x > 760:
            t = y / height
            return (
                int(26 + 18 * t),
                int(28 + 16 * t),
                int(36 + 22 * t),
                255,
            )
        if not in_round_rect(x, y, 40, 30, 760, 420, 14):
            t = y / height
            return (
                int(26 + 18 * t),
                int(28 + 16 * t),
                int(36 + 22 * t),
                255,
            )
        if y <= 82:
            return accent + (255,)
        if 40 <= x <= 214:
            if y >= 395:
                return panel + (255,)
            return (242, 242, 245, 255)
        if y >= 395:
            return panel + (255,)
        if y < 110 and 230 <= x <= 748:
            return (250, 250, 252, 255)
        col = (x - 230) // 172
        row = (y - 120) // 128
        if 0 <= col < 3 and 0 <= row < 2:
            bx = 230 + col * 172
            by = 120 + row * 128
            if in_round_rect(x, y, bx, by, bx + 156, by + 112, 10):
                return (232, 236, 244, 255)
        return (250, 250, 252, 255)

    write_png(path, width, height, pixel)


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else "."
    os.makedirs(out_dir, exist_ok=True)
    make_desktop(os.path.join(out_dir, "desktop-xfce.png"), (52, 101, 164), (34, 40, 52))
    make_desktop(os.path.join(out_dir, "desktop-lxqt.png"), (38, 120, 110), (30, 38, 42))

    if len(sys.argv) > 2:
        plymouth_dir = sys.argv[2]
        os.makedirs(plymouth_dir, exist_ok=True)
        make_progress_box(os.path.join(plymouth_dir, "progress_box.png"))
        make_progress_bar(os.path.join(plymouth_dir, "progress_bar.png"))


if __name__ == "__main__":
    main()
