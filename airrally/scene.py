# SPDX-License-Identifier: GPL-3.0-or-later
"""How the scene moves: numbers and scenery events, read from the user's own copy of the game.

Only names and addresses are written here (sys/main.dol, USA, SOME01 rev 0).
"""

import struct

from . import chart as charts

FLOATS = {
    "view_w": 0x80324310, "view_h": 0x80324314, "focus": 0x80324318, "centre_x": 0x8032431C,
    "centre_y": 0x80324320, "near": 0x80324324, "far": 0x80324328, "sky_y": 0x8032432C,
    "plane_scale": 0x803243AC, "plane_ease": 0x80324384,
    "p1_x": 0x803243A0, "p1_y": 0x803243A4, "p2_x": 0x803243BC,
    "p1_hit_x": 0x80324390, "p1_hit_y": 0x803243B4, "p2_hit_x": 0x803243C0,
    "p1_toss_x": 0x8032436C, "p1_toss_y": 0x803243B8, "p2_toss_x": 0x803243C4,
    "p1_bob": 0x80324334, "p2_bob": 0x80324338, "bob_size": 0x803243C8, "bob_x": 0x8032435C,
    "shuttle_floor": 0x803243D4,
    "toss_ticks": 0x803242C8, "toss_curve": 0x803242C4, "toss_angle_from": 0x803242CC, "toss_angle_to": 0x803242D0,
    "hit_curve": 0x803242D4, "hit_angle_from": 0x803242DC, "hit_angle_to": 0x803242E0,
    "pop_ticks": 0x80324284, "pop_curve": 0x803242AC, "pop_spin": 0x803242B0,
    "pop_early_x": 0x803242A8, "pop_late_z": 0x803242B4,
    "early_sound_delay": 0x80324294,
    "speed_base": 0x803242EC, "speed_percent": 0x803242F0, "speed_ease": 0x803243D8,
    "cloud_x": 0x803243E0, "cloud_y": 0x803243E4, "cloud_y_near": 0x803243A4, "cloud_y_side": 0x803243E8,
    "cloud_z": 0x803243F8, "cloud_z_side": 0x803243FC, "cloud_scale": 0x803243C8, "cloud_scale_random": 0x8032432C,
    "hill_scale": 0x80324424, "snow_y": 0x803243F4, "scenery_return": 0x80324428,
    "effect_row": 0x8032435C, "flash_scale_to": 0x80324360, "flash_ticks": 0x80324364,
    "puff_scale_from": 0x80324378, "puff_scale_to": 0x80324384, "puff_ticks": 0x80324394,
    "puff_radius": 0x8032438C,
}
IMMEDIATES = {"layer_near": 0x80060850, "layer_far": 0x80060858, "layer_sky": 0x80060978,
              "layer_overlay": 0x800609AC, "trail_opacity": 0x8006196C, "trail_opacity_first": 0x80061960,
              "clouds": 0x80062300}
SCENERY_TABLE = 0x80250A30
SCENERY_SETS, SCENERY_ROWS, SCENERY_SIZE = 3, 16, 0x28

EVENTS = {0x202: "toss", 0x206: "cloud_shape", 0x207: "speed", 0x209: "tint", 0x20A: "tint_fade",
          0x20E: "talk", 0x20F: "night", 0x215: "snow", 0x216: "ready", 0x201: "distance"}


def scenery(dol):
    sets = []
    for s in range(SCENERY_SETS):
        rows = []
        for r in range(SCENERY_ROWS):
            data = dol.read(SCENERY_TABLE + (s * SCENERY_ROWS + r) * SCENERY_SIZE, SCENERY_SIZE)
            x, y, z, vx, scale = struct.unpack_from(">5f", data, 0)
            loop, tint, sheet = struct.unpack_from(">3B", data, 0x14)
            anim, _, frame, night, _, night_frame = struct.unpack_from(">hhihhi", data, 0x18)
            rows.append({"pos": [x, y, z], "speed_x": vx, "scale": scale, "loop": bool(loop), "tint": bool(tint),
                         "sheet": sheet, "anim": anim, "frame": frame, "night": night, "night_frame": night_frame})
        sets.append(rows)
    return sets


def build(dol):
    events, _, origin, _ = charts.main_events(dol)
    constants = {name: dol.f32(address) for name, address in FLOATS.items()}
    constants.update({name: dol.u32(address) & 0xFFFF for name, address in IMMEDIATES.items()})
    listed = [{"tick": tick - origin, "kind": EVENTS[op], "which": a0, "args": args}
              for tick, op, a0, args in sorted(events, key=lambda e: e[0]) if op in EVENTS]
    return {"constants": constants, "scenery": scenery(dol), "events": listed}
