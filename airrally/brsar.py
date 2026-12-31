# SPDX-License-Identifier: GPL-3.0-or-later
"""Reader for the parts of a BRSAR sound archive (NW4R) that this project needs."""

import struct


def u16(d, o):
    return struct.unpack_from(">H", d, o)[0]


def u32(d, o):
    return struct.unpack_from(">I", d, o)[0]


class Archive:
    def __init__(self, data):
        if data[:4] != b"RSAR":
            raise ValueError("not a BRSAR sound archive")
        self.d = data
        symb, _, info, _, _, _ = struct.unpack_from(">6I", data, 16)
        self.names = symb + 8
        self.base = info + 8
        self.tables = [self._ref(self.base + 8 * i) for i in range(6)]  # sound, bank, player, file, group, count

    def _ref(self, o):
        """A DataRef is {u8 type, u8 datatype, u16 pad, u32 offset}."""
        return self.base + u32(self.d, o + 4)

    def _entry(self, table, i):
        return self._ref(self.tables[table] + 4 + 8 * i)

    def sound(self, i):
        d = self.d
        o = self._entry(0, i)
        return {
            "file": u32(d, o + 4), "player": u32(d, o + 8), "volume": d[o + 0x14],
            "type": d[o + 0x16],  # 1 sequence, 2 stream, 3 wave
            "extra": self._ref(o + 0x18),
        }

    def name(self, i):
        """The sound's label, as stored in the archive."""
        d = self.d
        index = u32(d, self._entry(0, i))
        offsets = self.names + u32(d, self.names)
        start = self.names + u32(d, offsets + 4 + 4 * index)
        return d[start:d.index(b"\0", start)].decode("ascii", "replace")

    def sequence_info(self, i):
        e = self.sound(i)["extra"]
        return {"offset": u32(self.d, e), "bank": u32(self.d, e + 4), "tracks": u32(self.d, e + 8),
                "priority": self.d[e + 12]}

    def bank_file(self, i):
        return u32(self.d, self._entry(1, i) + 4)

    def player_limit(self, i):
        """How many sounds this sound player lets play at the same time."""
        return self.d[self._entry(2, i) + 4]

    def file_blocks(self, file_id):
        """(main data, wave data) of one file, as bytes."""
        d = self.d
        o = self._entry(3, file_id)
        positions = self._ref(o + 0x14)
        pos = self._ref(positions + 4)
        group, index = struct.unpack_from(">II", d, pos)
        g = self._entry(4, group)
        items = self._ref(g + 0x20)
        item = self._ref(items + 4 + 8 * index)
        fid, off, size, woff, wsize = struct.unpack_from(">5I", d, item)
        if fid != file_id:
            raise ValueError("sound archive group table does not match file %d" % file_id)
        start = u32(d, g + 0x10) + off
        wstart = u32(d, g + 0x18) + woff
        return d[start:start + size], d[wstart:wstart + wsize]


def rwar_waves(data):
    """Split a wave archive (RWAR) into its RWAV entries."""
    if data[:4] != b"RWAR":
        raise ValueError("not a wave archive")
    table = u32(data, 0x10)
    body = u32(data, 0x18)
    out = []
    for i in range(u32(data, table + 8)):
        entry = table + 12 + 12 * i
        start = body + u32(data, entry + 4)
        out.append(data[start:start + u32(data, start + 8)])
    return out


class Bank:
    """RBNK: maps (program, key) to an instrument."""

    def __init__(self, data):
        if data[:4] != b"RBNK":
            raise ValueError("not a sound bank")
        self.d = data
        self.data = u32(data, 0x10) + 8

    def instrument(self, program, key, velocity=127):
        d = self.d
        if not 0 <= program < u32(d, self.data):
            return None
        ref = self.data + 4 + 8 * program
        value = key
        for _ in range(3):
            kind = d[ref + 1]
            addr = self.data + u32(d, ref + 4)
            if kind == 1:
                return self._param(addr)
            if kind == 2:  # range table
                count = d[addr]
                keys = d[addr + 1:addr + 1 + count]
                index = next((n for n, hi in enumerate(keys) if value <= hi), None)
                if index is None:
                    return None
                table = addr + ((1 + count + 3) & ~3)
            elif kind == 3:  # index table
                low, high = d[addr], d[addr + 1]
                if not low <= value <= high:
                    return None
                index = value - low
                table = addr + 4
            else:
                return None
            ref = table + 8 * index
            value = velocity
        return None

    def _param(self, a):
        wave, attack, decay, sustain, release, hold = struct.unpack_from(">i5B", self.d, a)
        # +9 data location, +10 note-off type, +11 alternate, +12 key, +13 volume, +14 pan, +15 surround, +16 tune
        _loc, _off, _alt, key, volume, pan, _span = struct.unpack_from(">7B", self.d, a + 9)
        tune = struct.unpack_from(">f", self.d, a + 16)[0]
        return {"wave": wave, "attack": attack, "decay": decay, "sustain": sustain, "release": release,
                "hold": hold, "key": key, "volume": volume, "pan": pan, "tune": tune}
