# SPDX-License-Identifier: GPL-3.0-or-later
"""Sprite sheets and cell animations: Yaz0 > U8 > BRCAD + TPL.

The texture decoders and write_png are copied from tools/stage_snapshot.py of our own
Rhythm-Heaven-Fever-VR repository (commit 9435ae9 plus working changes), same licence.
"""

import os
import struct
import zlib

_RGB5A3 = None


def _tile_order(width, height, bw, bh):
    """Yield (x, y) of each block in GX texture order."""
    for by in range(0, height, bh):
        for bx in range(0, width, bw):
            yield bx, by


def _rgb5a3_table():
    table = []
    for v in range(0x10000):
        if v & 0x8000:
            r, g, b, a = (v >> 10) & 31, (v >> 5) & 31, v & 31, 255
            table.append(bytes(((r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2), a)))
        else:
            a, r, g, b = (v >> 12) & 7, (v >> 8) & 15, (v >> 4) & 15, v & 15
            table.append(bytes((r * 17, g * 17, b * 17, (a << 5) | (a << 2) | (a >> 1))))
    return table


def decode_texture(fmt, width, height, data, palette=None):
    """Decode a GX texture to RGBA rows. Returns bytes of width*height*4, or None if unsupported."""
    global _RGB5A3
    out = bytearray(width * height * 4)
    pos = 0

    def put_row(x, y, row_rgba, count):
        if y < height:
            n = min(count, width - x)
            if n > 0:
                o = (y * width + x) * 4
                out[o:o + n * 4] = row_rgba[:n * 4]

    if fmt == 6:  # RGBA8: 4x4 blocks, 32 bytes of AR pairs then 32 bytes of GB pairs
        for bx, by in _tile_order(width, height, 4, 4):
            ar, gb = data[pos:pos + 32], data[pos + 32:pos + 64]
            pos += 64
            for r in range(4):
                row = bytearray(16)
                row[0::4] = ar[r * 8 + 1:r * 8 + 8:2]
                row[1::4] = gb[r * 8:r * 8 + 8:2]
                row[2::4] = gb[r * 8 + 1:r * 8 + 8:2]
                row[3::4] = ar[r * 8:r * 8 + 8:2]
                put_row(bx, by + r, row, 4)
    elif fmt == 5:  # RGB5A3: 4x4 blocks of 16-bit pixels
        if _RGB5A3 is None:
            _RGB5A3 = _rgb5a3_table()
        table = _RGB5A3
        for bx, by in _tile_order(width, height, 4, 4):
            px = struct.unpack_from(">16H", data, pos)
            pos += 32
            for r in range(4):
                put_row(bx, by + r, b"".join([table[v] for v in px[r * 4:r * 4 + 4]]), 4)
    elif fmt in (8, 9):  # C4 / C8 with a palette
        if palette is None:
            return None
        if fmt == 9:
            for bx, by in _tile_order(width, height, 8, 4):
                for r in range(4):
                    put_row(bx, by + r, b"".join([palette[i] for i in data[pos:pos + 8]]), 8)
                    pos += 8
        else:
            for bx, by in _tile_order(width, height, 8, 8):
                for r in range(8):
                    idx = []
                    for byte in data[pos:pos + 4]:
                        idx += (byte >> 4, byte & 15)
                    pos += 4
                    put_row(bx, by + r, b"".join([palette[i] for i in idx]), 8)
    else:
        return None
    return bytes(out)


def texture_bytes(fmt, width, height):
    bw, bh, bytes_per_block = {5: (4, 4, 32), 6: (4, 4, 64), 8: (8, 8, 32), 9: (8, 4, 32)}.get(fmt, (4, 4, 0))
    return ((width + bw - 1) // bw) * ((height + bh - 1) // bh) * bytes_per_block


def decode_palette(fmt, count, data):
    global _RGB5A3
    out = []
    for (v,) in struct.iter_unpack(">H", data[:count * 2]):
        if fmt == 0:    # IA8
            out.append(bytes((v & 255, v & 255, v & 255, v >> 8)))
        elif fmt == 1:  # RGB565
            r, g, b = v >> 11, (v >> 5) & 63, v & 31
            out.append(bytes(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2), 255)))
        else:           # RGB5A3
            if _RGB5A3 is None:
                _RGB5A3 = _rgb5a3_table()
            out.append(_RGB5A3[v])
    out += [b"\0\0\0\0"] * (256 - len(out))
    return out


def write_png(path, width, height, rgba):
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)
    stride = width * 4
    raw = b"".join(b"\0" + rgba[y * stride:(y + 1) * stride] for y in range(height))
    with open(path, "wb") as fh:
        fh.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
                 + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def yaz0(data):
    if data[:4] != b"Yaz0":
        return data
    size = struct.unpack_from(">I", data, 4)[0]
    out = bytearray()
    p = 16
    while len(out) < size:
        code = data[p]
        p += 1
        for bit in range(8):
            if len(out) >= size:
                break
            if code & (0x80 >> bit):
                out.append(data[p])
                p += 1
            else:
                a, b = data[p], data[p + 1]
                p += 2
                distance = ((a & 15) << 8 | b) + 1
                length = a >> 4
                if length:
                    length += 2
                else:
                    length = data[p] + 18
                    p += 1
                for _ in range(length):
                    out.append(out[-distance])
    return bytes(out)


def u8_files(data):
    """{path: contents} of a U8 archive."""
    if data[:4] != b"U\xaa8-":
        raise ValueError("not a U8 archive")
    root = struct.unpack_from(">I", data, 4)[0]
    total = struct.unpack_from(">I", data, root + 8)[0]
    strings = root + 12 * total
    out, stack = {}, []
    for i in range(1, total):
        head, offset, size = struct.unpack_from(">III", data, root + 12 * i)
        while stack and stack[-1][1] <= i:
            stack.pop()
        start = strings + (head & 0xFFFFFF)
        name = data[start:data.index(b"\0", start)].decode("ascii")
        if name in ("..", "") or "/" in name or "\\" in name or ":" in name:
            raise ValueError("unsafe file name in archive")
        if head >> 24:
            stack.append((name, size))
        else:
            out["/".join([n for n, _ in stack if n != "."] + [name])] = data[offset:offset + size]
    return out


def tpl_textures(data):
    """Decode every texture of a TPL to (width, height, rgba or None)."""
    _, count, table = struct.unpack_from(">III", data, 0)
    out = []
    for i in range(count):
        header, clut = struct.unpack_from(">II", data, table + 8 * i)
        height, width, fmt, pixels = struct.unpack_from(">HHII", data, header)
        palette = None
        if clut:
            entries, _, _, clut_format, clut_data = struct.unpack_from(">HBBII", data, clut)
            palette = decode_palette(clut_format, entries, data[clut_data:clut_data + 2 * entries])
        size = texture_bytes(fmt, width, height)
        out.append((width, height, decode_texture(fmt, width, height, data[pixels:pixels + size], palette)))
    return out


def brcad(data):
    """Cells (lists of sprite parts) and animations (lists of keys)."""
    _, _, sheet, _, width, height, cell_count, _ = struct.unpack_from(">IB3x6H", data, 0)
    p = 20
    cells = []
    for _ in range(cell_count):
        count = struct.unpack_from(">H", data, p)[0]
        p += 4
        parts = []
        for _ in range(count):
            x, y, w, h, palette, px, py = struct.unpack_from(">5H2x2h", data, p)
            sx, sy, angle = struct.unpack_from(">3f", data, p + 0x10)
            flip_x, flip_y, opacity = struct.unpack_from(">3B", data, p + 0x1C)
            parts.append({"src": [x, y, w, h], "palette": palette, "pos": [px, py], "scale": [sx, sy],
                          "angle": angle, "flip": [bool(flip_x), bool(flip_y)], "opacity": opacity})
            p += 32
        cells.append(parts)
    count = struct.unpack_from(">H", data, p)[0]
    p += 4
    animations = []
    for _ in range(count):
        keys_count = struct.unpack_from(">H", data, p)[0]
        p += 4
        keys = []
        for _ in range(keys_count):
            cell, frames, px, py, sx, sy, angle, opacity = struct.unpack_from(">HHhhfffB", data, p)
            keys.append({"cell": cell, "frames": frames, "pos": [px, py], "scale": [sx, sy],
                         "angle": angle, "opacity": opacity})
            p += 24
        animations.append(keys)
    return {"sheet": sheet, "width": width, "height": height, "cells": cells, "animations": animations}


def export(szs, out_dir):
    """Write every texture of the archive as PNG and every BRCAD as a dict. Returns the description."""
    files = u8_files(yaz0(szs))
    os.makedirs(out_dir, exist_ok=True)
    result = {"textures": [], "animations": {}, "skipped": []}
    for path, data in sorted(files.items()):
        stem = os.path.splitext(os.path.basename(path))[0]
        if path.lower().endswith(".tpl"):
            for i, (width, height, rgba) in enumerate(tpl_textures(data)):
                if rgba is None:
                    result["skipped"].append("%s texture %d: format not supported" % (path, i))
                    continue
                name = "%s_%02d.png" % (stem, i)
                write_png(os.path.join(out_dir, name), width, height, rgba)
                result["textures"].append({"tpl": stem, "index": i, "file": name, "w": width, "h": height})
        elif path.lower().endswith(".brcad"):
            result["animations"][stem] = brcad(data)
        else:
            result["skipped"].append(path)
    return result
