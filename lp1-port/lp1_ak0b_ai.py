r"""LP1's Sepia (uAk0B) AI script for LP2's script interpreter (Foes, 2026-12-02; parity s104-EN08).
Python 3 stdlib only. Reads the player's own LP1 exe (source-files\LP1\LostPlanetDX10.exe, read only) and writes ONE
new file, <out>\lpc\akrid\ak0b_think.bin (default game\LP2\nativePC). Never touches Capcom's files.

    python lp1_ak0b_ai.py [--out <game>\nativePC] [--dry]

Why: LP2's cThinkEmAk0B runs LP2's own Sepia script (cThinkScript bytecode 0x0177CF70 / 0x0177D2A4 / 0x0177D2F8);
LP1's cThinkEmAk0B (slot 45 0x006E6E50, slot 43 0x006E6820) runs LP1's: models 0xB / 0x8B -> main 0x00C7B1B0 with the
"pre" script 0x00C7B194, the targeted script 0x00C7B498. The bytecode format is the same in both games (ops 0..0x24,
lp1_events.py NPC_NAME), so lp1_ak0b.cpp hands LP2's interpreter (FUN_00936090) LP1's tables on LP1 stages.

File layout (little endian): "AK0B" u32 version 1 | u32 root count (3: main, pre, tgt) | u32 root offsets[3] |
u32 reloc count | u32 reloc offsets[] (dword positions holding a CALL target, stored as an offset) | u32 data size |
data (the functions' dwords, concatenated). The runtime adds the buffer's address to every relocated dword.
"""
import argparse
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402
import lp1_events as EV  # noqa: E402

GAME2 = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC")
ROOTS = [("main", 0x00C7B1B0), ("pre", 0x00C7B194), ("tgt", 0x00C7B498)]   # LP1 cThinkEmAk0B, models 0xB / 0x8B


def build(pe):
    funcs, order, todo = {}, [], [a for _, a in ROOTS]
    while todo:
        a = todo.pop(0)
        if a in funcs:
            continue
        ins = EV.decode_npc_func(pe, a)
        funcs[a] = ins
        order.append(a)
        todo += [x["args"][0] for x in ins if x["op"] == 0xD]
    off, pos = {}, 0
    for a in order:
        last = funcs[a][-1]
        n = (last["addr"] - a) // 4 + 1 + len(last["args"])
        off[a] = pos
        pos += 4 * n
    data, relocs = bytearray(), []
    for a in order:
        last = funcs[a][-1]
        n = (last["addr"] - a) // 4 + 1 + len(last["args"])
        words = list(struct.unpack("<%dI" % n, pe.raw(a, 4 * n)))
        for x in funcs[a]:
            if x["op"] == 0xD:
                i = (x["addr"] - a) // 4 + 1
                tgt = words[i]
                if tgt not in off:
                    raise ValueError("CALL %08X at %08X: not a decoded function" % (tgt, x["addr"]))
                words[i] = off[tgt]
                relocs.append(off[a] + 4 * i)
        data += struct.pack("<%dI" % n, *words)
    stats = {"functions": len(order), "bytes": len(data), "relocs": len(relocs),
             "acts": sorted({"%04X" % x["args"][0] for f in funcs.values() for x in f if x["op"] in (9, 0xA)}),
             "conds": sorted({"%08X" % x["args"][0] for f in funcs.values() for x in f if x["op"] in EV.NPC_COND})}
    head = b"AK0B" + struct.pack("<II", 1, len(ROOTS)) + struct.pack("<%dI" % len(ROOTS), *[off[a] for _, a in ROOTS])
    head += struct.pack("<I", len(relocs)) + struct.pack("<%dI" % len(relocs), *relocs) + struct.pack("<I", len(data))
    return head + bytes(data), stats


def main():
    ap = argparse.ArgumentParser(description="LP1 Sepia AI script -> lpc\\akrid\\ak0b_think.bin")
    ap.add_argument("--out", default=GAME2, help="the game's nativePC folder (writes <out>\\lpc\\akrid\\ak0b_think.bin)")
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    pe = mtlib.PE(mtlib.LP1_EXE)
    blob, st = build(pe)
    print("ak0b think: %(functions)d functions, %(bytes)d bytes, %(relocs)d CALL relocations" % st)
    print("  acts %s" % " ".join(st["acts"]))
    print("  conditions %s" % " ".join(st["conds"]))
    out = a.out
    if os.path.basename(os.path.normpath(out)).lower() != "nativepc":
        out = os.path.join(out, "nativePC") if os.path.isdir(os.path.join(out, "nativePC")) else out
    path = os.path.join(out, "lpc", "akrid", "ak0b_think.bin")
    if a.dry:
        print("dry: would write %s" % path)
        return
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if os.path.exists(path) and open(path, "rb").read() == blob:
        print("unchanged %s" % path)
        return
    tmp = path + ".tmp"
    open(tmp, "wb").write(blob)
    os.replace(tmp, path)
    print("wrote %s" % path)


if __name__ == "__main__":
    main()
