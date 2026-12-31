# SPDX-License-Identifier: GPL-3.0-or-later
"""NW4R sequence (RSEQ) command decoder."""

import struct

# Commands with one unsigned byte argument.
U8 = {0xb0: "timebase", 0xb1: "env_hold", 0xb2: "monophonic", 0xb3: "velocity_range",
      0xb4: "biquad_type", 0xb5: "biquad_value", 0xc0: "pan", 0xc1: "volume", 0xc2: "main_volume",
      0xc3: "transpose", 0xc4: "pitch_bend", 0xc5: "bend_range", 0xc6: "priority", 0xc7: "note_wait",
      0xc8: "tie", 0xc9: "porta_key", 0xca: "mod_depth", 0xcb: "mod_speed", 0xcc: "mod_type",
      0xcd: "mod_range", 0xce: "porta_switch", 0xcf: "porta_time", 0xd0: "attack", 0xd1: "decay",
      0xd2: "sustain", 0xd3: "release", 0xd4: "loop_start", 0xd5: "volume2", 0xd6: "print_var",
      0xd7: "surround_pan", 0xd8: "lpf_cutoff", 0xd9: "fx_send_a", 0xda: "fx_send_b",
      0xdb: "main_send", 0xdc: "init_pan", 0xdd: "mute", 0xde: "fx_send_c", 0xdf: "damper"}
SIGNED = {"pitch_bend", "transpose", "surround_pan"}
S16 = {0xe0: "mod_delay", 0xe1: "tempo", 0xe3: "sweep_pitch"}
NOARG = {0xfb: "env_reset", 0xfc: "loop_end", 0xfd: "return", 0xff: "end"}
EX_NAMES = {0x80: "set", 0x81: "add", 0x82: "sub", 0x83: "mul", 0x84: "div", 0x85: "shift",
            0x86: "rand", 0x87: "and", 0x88: "or", 0x89: "xor", 0x8a: "not", 0x8b: "mod",
            0x90: "eq", 0x91: "ge", 0x92: "gt", 0x93: "le", 0x94: "lt", 0x95: "ne", 0xe0: "user"}


class SequenceError(ValueError):
    pass


class Command:
    __slots__ = ("name", "args", "conditional", "random", "variable", "ramp", "next")

    def __init__(self, name):
        self.name = name
        self.args = []
        self.conditional = False
        self.random = None    # (low, high) replaces the last argument
        self.variable = None  # variable number replaces the last argument
        self.ramp = None      # ticks over which the value is reached
        self.next = 0

    def __repr__(self):
        extra = "".join(" %s=%r" % (k, getattr(self, k)) for k in ("random", "variable", "ramp")
                        if getattr(self, k) is not None)
        return "%s%s %r%s" % ("if " if self.conditional else "", self.name, self.args, extra)


def varlen(data, p):
    value = 0
    while True:
        b = data[p]
        p += 1
        value = (value << 7) | (b & 0x7f)
        if not b & 0x80:
            return value, p


def u24(data, p):
    return int.from_bytes(data[p:p + 3], "big")


def decode(data, p):
    """Decode the command at P of the sequence body."""
    conditional = False
    time_kind = None
    last = None  # "random" or "variable"
    while True:
        op = data[p]
        if op == 0xa2:
            conditional = True
        elif op == 0xa3:
            time_kind = "fixed"
        elif op in (0xa0, 0xa1):
            last = "random" if op == 0xa0 else "variable"
        elif op in (0xa4, 0xa5):
            raise SequenceError("random or variable ramp times (command 0x%02X) are not supported" % op)
        else:
            break
        p += 1
    p += 1

    def last_arg(read):
        nonlocal p
        if last == "random":
            c.random = struct.unpack_from(">hh", data, p)
            p += 4
        elif last == "variable":
            c.variable = data[p]
            p += 1
        else:
            value, p = read(p)
            c.args.append(value)

    def byte(q):
        return data[q], q + 1

    def sbyte(q):
        return struct.unpack_from(">b", data, q)[0], q + 1

    def short(q):
        return struct.unpack_from(">h", data, q)[0], q + 2

    if op < 0x80:
        c = Command("note")
        c.args = [op, data[p]]
        p += 1
        last_arg(lambda q: varlen(data, q))
    elif op == 0x80 or op == 0x81:
        c = Command("wait" if op == 0x80 else "program")
        last_arg(lambda q: varlen(data, q))
    elif op == 0x88:
        c = Command("open_track")
        c.args = [data[p], u24(data, p + 1)]
        p += 4
    elif op in (0x89, 0x8a):
        c = Command("jump" if op == 0x89 else "call")
        c.args = [u24(data, p)]
        p += 3
    elif op in U8:
        c = Command(U8[op])
        last_arg(sbyte if U8[op] in SIGNED else byte)
    elif op in S16:
        c = Command(S16[op])
        last_arg(short)
    elif op == 0xfe:
        c = Command("alloc_tracks")
        c.args = [struct.unpack_from(">H", data, p)[0]]
        p += 2
    elif op in NOARG:
        c = Command(NOARG[op])
    elif op == 0xf0:
        sub = data[p]
        p += 1
        if sub not in EX_NAMES:
            raise SequenceError("unknown extended command 0x%02X" % sub)
        c = Command("var_" + EX_NAMES[sub])
        c.args = [data[p]]
        p += 1
        last_arg(short)
    else:
        raise SequenceError("unknown sequence command 0x%02X" % op)
    if time_kind:
        c.ramp = struct.unpack_from(">h", data, p)[0]
        p += 2
    c.conditional = conditional
    c.next = p
    return c


def body(rseq):
    """The command bytes of an RSEQ file."""
    if rseq[:4] != b"RSEQ":
        raise SequenceError("not a sequence file")
    block = struct.unpack_from(">I", rseq, 0x10)[0]
    size, start = struct.unpack_from(">II", rseq, block + 4)
    return rseq[block + start:block + size]
