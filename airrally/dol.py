# SPDX-License-Identifier: GPL-3.0-or-later
"""Read the game executable by memory address."""

import struct


class Dol:
    def __init__(self, data):
        self.data = data
        head = struct.unpack_from(">54I", data, 0)
        self.sections = [(head[i], head[18 + i], head[36 + i]) for i in range(18) if head[36 + i]]

    def offset(self, address, size=4):
        for off, base, length in self.sections:
            if base <= address and address + size <= base + length:
                return address - base + off
        raise ValueError("address %08X is not in the executable" % address)

    def read(self, address, size):
        off = self.offset(address, size)
        return self.data[off:off + size]

    def u16(self, address):
        return struct.unpack(">H", self.read(address, 2))[0]

    def u32(self, address):
        return struct.unpack(">I", self.read(address, 4))[0]

    def f32(self, address):
        return struct.unpack(">f", self.read(address, 4))[0]
