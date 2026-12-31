# SPDX-License-Identifier: GPL-3.0-or-later
"""Nintendo DSP-ADPCM and the RWAV wave container."""

import array
import struct


def decode_adpcm(data, offset, coefs, hist1, hist2, count):
    """Decode COUNT samples of DSP-ADPCM starting at OFFSET. 8-byte frames of 14 samples."""
    out = array.array("h", bytes(2 * count))
    n = 0
    pos = offset
    h1, h2 = hist1, hist2
    while n < count:
        header = data[pos]
        scale = 1 << (header & 15)
        index = (header >> 4) & 7
        c1, c2 = coefs[2 * index], coefs[2 * index + 1]
        for byte in data[pos + 1:pos + 8]:
            for nibble in (byte >> 4, byte & 15):
                if nibble > 7:
                    nibble -= 16
                x = ((nibble * scale << 11) + 1024 + c1 * h1 + c2 * h2) >> 11
                if x > 32767:
                    x = 32767
                elif x < -32768:
                    x = -32768
                h2, h1 = h1, x
                if n < count:
                    out[n] = x
                    n += 1
        pos += 8
    return out


def samples_from_nibbles(nibbles):
    return nibbles // 16 * 14 + max(0, nibbles % 16 - 2)


def decode_rwav(data):
    """Return {rate, loop, loop_start, channels: [array('h'), ...]}."""
    if data[:4] != b"RWAV":
        raise ValueError("not an RWAV wave")
    info = struct.unpack_from(">I", data, 0x10)[0] + 8
    body = struct.unpack_from(">I", data, 0x18)[0] + 8
    codec, loop, nch, rate_hi = struct.unpack_from(">4B", data, info)
    rate = (rate_hi << 16) | struct.unpack_from(">H", data, info + 4)[0]
    loop_start, end, table, data_offset = struct.unpack_from(">4I", data, info + 8)
    channels = []
    for c in range(nch):
        ci = info + struct.unpack_from(">I", data, info + table + 4 * c)[0]
        chan_offset, adpcm_offset = struct.unpack_from(">II", data, ci)
        if codec == 2:
            a = info + adpcm_offset
            coefs = struct.unpack_from(">16h", data, a)
            _, hist1, hist2 = struct.unpack_from(">3h", data, a + 32)
            count = samples_from_nibbles(end) + 1  # the end address is the last sample itself
            channels.append(decode_adpcm(data, body + chan_offset, coefs, hist1, hist2, count))
        elif codec == 1:
            start = body + chan_offset
            channels.append(array.array("h", struct.unpack_from(">%dh" % end, data, start)))
        elif codec == 0:
            start = body + chan_offset
            channels.append(array.array("h", [v * 256 for v in struct.unpack_from(">%db" % end, data, start)]))
        else:
            raise ValueError("unknown wave codec %d" % codec)
    return {"rate": rate, "loop": bool(loop),
            "loop_start": samples_from_nibbles(loop_start) if codec == 2 else loop_start,
            "channels": channels}
