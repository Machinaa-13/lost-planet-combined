"""LP1 radio callers: speaker number -> name plate (Callsign, 2026-11-05). Stdlib only; reads, never writes game files.

LP1's radio window (uIdMessage00, update 0x0095CC70) shows the speaker of an in-game radio message (msg_eng_02,
control cell 0x12B, param = speaker) as a NAME PLATE: layout part "006_char_name" gets sprite speaker + 6 of
message\\design_jpn\\mess-design (rSprAnm) on the texture mess-design_BM (448x432 DXT5, white glyphs in alpha).
This script prints, for each speaker: the sprite, its rectangle on the texture, how many radio messages use it, and
the name our DLL draws (work\\dll\\src\\lp1\\lp1_radio_ui.cpp kCallers, transcribed from the plates). With --crops DIR it
also writes each plate as a PNG (alpha as grey) so the transcription can be checked; put DIR under work\\scratch
(LP1 content, not for git).

    python lp1_speakers.py [--arc game\\LP1ref\\nativePC\\ZZPack2\\core_eng.arc] [--crops work\\scratch\\callsign\\plates]
"""
import argparse, collections, os, struct, sys, zlib
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib, lp1_mission

# what lp1_radio_ui.cpp draws (speaker 0..13); 14..16 reach voice-meter circles, not names (LP1 never uses them)
NAMES = ["Gale", "Luka", "Rick", "Yuri", "Basil", "Joe", "Bandero", "Keith", "Chappy", "Bambino", "Doug",
         "Garrett", "Unknown", "Commander"]
SPRITE_BASE = 6     # 0x0095CC70: switch (speaker) -> sprite speaker + 6 (0..16)


def spr_anm(d):
    """rSprAnm: u32 magic, u16 count, u16 ?, 16 x 8-byte records, then per sprite u32 frames + frames x 20 bytes
    (+0 u8 x lo, u8 y lo, ...; +8 u16 w, u16 h; +14 u16 high bits: 1 = x + 256, 4 = y + 256)."""
    n = struct.unpack_from("<H", d, 4)[0]
    o, out = 0x88, []
    for _ in range(n):
        frames = struct.unpack_from("<I", d, o)[0]
        f = d[o + 4:o + 24]
        hi = struct.unpack_from("<H", f, 14)[0]
        x = f[0] + (256 if hi & 1 else 0)
        y = f[1] + (256 if hi & 4 else 0)
        w, h = struct.unpack_from("<HH", f, 8)
        out.append((x, y, w, h))
        o += 4 + 20 * frames
    return out


def dxt5_alpha(d):
    """top mip alpha of an LP1 DXT5 rTexture -> (w, h, bytes)"""
    w, h = struct.unpack_from("<HH", d, 0x0C)
    off = struct.unpack_from("<I", d, 0x28)[0]
    a = bytearray(w * h)
    for by in range(h // 4):
        for bx in range(w // 4):
            o = off + (by * (w // 4) + bx) * 16
            a0, a1 = d[o], d[o + 1]
            bits = int.from_bytes(d[o + 2:o + 8], "little")
            if a0 > a1:
                pal = [a0, a1] + [((6 - i) * a0 + (i + 1) * a1) // 7 for i in range(6)]
            else:
                pal = [a0, a1] + [((4 - i) * a0 + (i + 1) * a1) // 5 for i in range(4)] + [0, 255]
            for k in range(16):
                a[(by * 4 + k // 4) * w + bx * 4 + k % 4] = pal[(bits >> (3 * k)) & 7]
    return w, h, a


def png_grey(path, w, h, px):
    raw = b"".join(b"\0" + bytes(px[y * w:(y + 1) * w]) for y in range(h))
    def chunk(t, b): return struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b) & 0xFFFFFFFF)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 0, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--arc", default=os.path.join(mtlib.ROOT, "game", "LP1ref", "nativePC", "ZZPack2", "core_eng.arc"))
    ap.add_argument("--crops", help="write each speaker's plate as <dir>\\speaker_NN.png")
    a = ap.parse_args()
    arc = mtlib.Arc(a.arc)
    anm = next(e.data for e in arc.entries if e.name.endswith("mess-design") and e.type == mtlib.lp1_type_id("rSprAnm"))
    tex = next(e.data for e in arc.entries if e.name.lower().endswith("mess-design_bm") and e.type == mtlib.lp1_type_id("rTexture"))
    sprites = spr_anm(anm)
    use = collections.Counter()
    for no in range(len(lp1_mission.msg_file(2))):
        m = lp1_mission.message(2, no)
        if m and m["speaker"] >= 0:
            use[m["speaker"]] += 1
    tw, th, alpha = dxt5_alpha(tex) if a.crops else (0, 0, None)
    if a.crops:
        os.makedirs(a.crops, exist_ok=True)
    print("speaker sprite  rect (x, y, w, h)     radio msgs  name")
    for sp in range(17):
        x, y, w, h = sprites[sp + SPRITE_BASE]
        name = NAMES[sp] if sp < len(NAMES) else "(voice-meter circle: no name; RADIO)"
        print("%7d %6d  %-20s %10d  %s" % (sp, sp + SPRITE_BASE, (x, y, w, h), use.get(sp, 0), name))
        if a.crops and x + w <= tw and y + h <= th:
            png_grey(os.path.join(a.crops, "speaker_%02d.png" % sp), w, h,
                     b"".join(bytes(alpha[(y + r) * tw + x:(y + r) * tw + x + w]) for r in range(h)))
    print("radio messages with a speaker: %d of %d" % (sum(use.values()), len(lp1_mission.msg_file(2))))


if __name__ == "__main__":
    main()
