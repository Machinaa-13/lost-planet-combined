r"""LP1's Akrid AI scripts for LP2's script interpreter, every ported class in one file (Foes2, 2026-12-03; parity
s104-EN08, m01-EN03). Python 3 stdlib only. Reads the player's own LP1 exe (source-files\LP1\LostPlanetDX10.exe, read
only) and writes ONE new file, lpc\akrid\akrid_think.bin (default game\LP2\nativePC\lpc). Never touches Capcom's files.

    python lp1_akrid_ai.py [--out <game>\nativePC\lpc] [--dry] [--list]

--out is the lpc folder, as for the other converters: the merge train and install.py's test installs pass an empty
folder that they copy into nativePC\lpc. A folder named nativePC, or a game folder (one with a nativePC subfolder), is
still accepted. (Foes3 2026-12-05: --out used to mean nativePC, so the train's file landed in nativePC\lpc\lpc\akrid,
the DLL found none, and s104_sepia_lp1_ai / s104_akrid_lp1_ai failed in every train.)

Why: LP2's Akrid thinks run LP2's rewrites of LP1's cThinkScript bytecode (same format, lp1_events.py NPC_NAME).
work\scratch\foes2\thinkcmp.py compares them table by table:
  uAk09 (Dongo)  LP2 replaced every LP1 "ACT 0x9000 + wait" (idle) with a call that plays LP2-only acts 0x96 / 0x97 /
                 0x98 when the target is more than 4 m above / below or gone; LP1 just idles.
  uAk00          LP2 measures distances in XZ (condition 0x6000001E) where LP1 measures 3D (0x6000001C), waits
                 seconds (WAITT) where LP1 waits frames (WAITF), and calls extra LP2 sub-scripts (0x01775EC0).
  uAk0B (Sepia)  LP2's own script (other acts, test 0x40000009): Foes' port (lp1_ak0b_ai.py, now this file).
  uAk01 / uAk0D  byte-identical to LP1 (no port). uAk0E: LP2 drops LP1's 1-in-2 child roll; its children come
                 from lp1_akrid.cpp's LP1 tick on LP1 stages (Kin2 / Map104), so the script is not swapped.
LP2 renumbered some cThink conditions / commands; LP1's numbers are translated here (read side by side, LP1
cThink::condition 0x006CAC10 / LP2 0x00913C10, LP1 cThink::eventCommand 0x006CA540 / LP2 0x00916290):
  condition 0x60000047 (moment flag & arg, LP1 +0x1148) -> 0x60000048: LP2's mMomentFlag is 64 bits and LP1's bits
            are its high dword (+0x113C; measured: the Sepia's walk event 0x08000000 lands there)
  conditions 0x60000052..0x60000060 -> +2 (LP2 inserted two); LP1 0x5E (stage == arg) becomes LP2 0x60, which LP2
            has no case for: lp1_akai.cpp answers it; LP1 0x60 (within arg cm of mInitPos) = LP2 0x62
  conditions 0x60000048..0x60000051: no checked LP2 equivalent -> refused (none in the ported scripts)
  command 0x60000027 -> 0x60000028, 0x60000028..0x6000002E -> +2 (LP2 inserted 0x27 and 0x29 = getLife)
Conditions 0..0x3F / 0x40000000..0x40000011 / 0x70000000.. and the class conditions 0..8 keep their numbers.

File layout (little endian): "AKAI" | u32 version 1 | u32 pair count | pairs (u32 LP2 table address, u32 offset of
LP1's function in data, u32 class id) | u32 reloc count | u32 reloc offsets[] (dword positions holding a CALL target,
stored as a data offset) | u32 data size | data (the functions' dwords). The runtime adds the buffer's address to every
relocated dword and hands LP2's script runner (FUN_00936090) LP1's function where LP2 passes the paired table.
"""
import argparse
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lpcio  # noqa: E402
import mtlib  # noqa: E402
import lp1_events as EV  # noqa: E402

GAME2 = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")
OUT_NAME = os.path.join("akrid", "akrid_think.bin")

# class id (the uAk number) -> [(what, LP2 table, LP1 table)]. LP1 tables from cThinkEm<class> slots 42 / 43 / 45
# (models / variants as LP1 picks them), LP2's from the twin slots 134 / 135 / 137.
CLASSES = {
    0x09: [   # cThinkEmAk09 (LP1 0x006E5870 / 0x006E58B0; LP2 0x009575A0 / 0x00957650), cThinkEmAk89 shares them
        ("start (variant != 5)", 0x0177B3B8, 0x00C79808),
        ("main, no target / target kind 1", 0x0177B448, 0x00C798A0),
        ("main, other targets", 0x0177B5F0, 0x00C79A60),
        ("pre", 0x0177B8D0, 0x00C79D68),
    ],
    0x00: [   # cThinkEmAk00 (LP1 0x006E2D90 / 0x006E2EC0 / 0x006E2EE0; LP2 0x00953C90 / 0x00953E50 / 0x00953E70)
        ("start variant 2", 0x017783B0, 0x00C76FA8),
        ("start variant 3", 0x01778488, 0x00C77080),
        ("start variant 4", 0x01778540, 0x00C770F8),
        ("start variant 5", 0x01778500, 0x00C758E4),
        ("start variant 6", 0x017785E8, 0x00C771A0),
        ("start variant 7", 0x01778690, 0x00C77248),
        ("main / start default", 0x01776A40, 0x00C754F4),
        ("targeted", 0x01778220, 0x00C76E18),
        ("main model 0x16 / 0x96, target kind 1", 0x017780E0, 0x00C76CE8),
        ("main model 0x16 / 0x96", 0x01778178, 0x00C76D80),
        ("main variant 6", 0x01778210, 0x00C7571C),
    ],
    0x0B: [   # cThinkEmAk0B, models 0xB / 0x8B (LP1 slots 45 / 43; Foes 2026-12-02)
        ("main", 0x0177CF70, 0x00C7B1B0),
        ("pre", 0x0177D2A4, 0x00C7B194),
        ("targeted", 0x0177D2F8, 0x00C7B498),
    ],
}


def cond_lp2(c):
    if c & 0xF0000000 != 0x60000000:
        return c
    n = c & 0x0FFFFFFF
    if n == 0x47:
        return 0x60000048
    if 0x48 <= n <= 0x51:
        raise ValueError("LP1 condition %08X has no checked LP2 number" % c)
    if 0x52 <= n <= 0x60:
        return c + 2
    if n > 0x60:
        raise ValueError("LP1 condition %08X unknown" % c)
    return c


def cmd_lp2(c):
    if c & 0xF0000000 != 0x60000000:
        return c
    n = c & 0x0FFFFFFF
    if n == 0x27:
        return 0x60000028
    if 0x28 <= n <= 0x2E:
        return c + 2
    if n > 0x2E:
        raise ValueError("LP1 command %08X unknown" % c)
    return c


def build(pe, classes):
    funcs, order, todo = {}, [], [a1 for cid in classes for _, _, a1 in CLASSES[cid]]
    while todo:
        a = todo.pop(0)
        if a in funcs:
            continue
        ins = EV.decode_npc_func(pe, a)
        funcs[a] = ins
        order.append(a)
        todo += [x["args"][0] for x in ins if x["op"] == 0xD]
    size = {}
    for a in order:
        last = funcs[a][-1]
        size[a] = (last["addr"] - a) // 4 + 1 + len(last["args"])
    off, pos = {}, 0
    for a in order:
        off[a] = pos
        pos += 4 * size[a]
    data, relocs, changed = bytearray(), [], {"cond": 0, "cmd": 0}
    for a in order:
        n = size[a]
        words = list(struct.unpack("<%dI" % n, pe.raw(a, 4 * n)))
        for x in funcs[a]:
            i = (x["addr"] - a) // 4 + 1   # first argument dword
            if x["op"] == 0xD:
                tgt = words[i]
                if tgt not in off:
                    raise ValueError("CALL %08X at %08X: not a decoded function" % (tgt, x["addr"]))
                words[i] = off[tgt]
                relocs.append(off[a] + 4 * i)
            elif x["op"] in EV.NPC_COND:
                v = cond_lp2(words[i])
                changed["cond"] += v != words[i]
                words[i] = v
            elif x["op"] == 0xB:
                v = cmd_lp2(words[i])
                changed["cmd"] += v != words[i]
                words[i] = v
        data += struct.pack("<%dI" % n, *words)
    pairs = [(t2, off[a1], cid) for cid in classes for _, t2, a1 in CLASSES[cid]]
    head = b"AKAI" + struct.pack("<II", 1, len(pairs))
    for p in pairs:
        head += struct.pack("<III", *p)
    head += struct.pack("<I", len(relocs)) + struct.pack("<%dI" % len(relocs), *relocs) + struct.pack("<I", len(data))
    stats = {"functions": len(order), "bytes": len(data), "relocs": len(relocs), "pairs": len(pairs),
             "conds": changed["cond"], "cmds": changed["cmd"]}
    return head + bytes(data), stats


def out_path(out):
    """<out>\\akrid\\akrid_think.bin for an lpc folder (train / install.py --out); a nativePC folder or a game folder
    gets its lpc\\ added."""
    out = os.path.normpath(out)
    if os.path.basename(out).lower() == "nativepc":
        out = os.path.join(out, "lpc")
    elif os.path.isdir(os.path.join(out, "nativePC")):
        out = os.path.join(out, "nativePC", "lpc")
    return os.path.join(out, OUT_NAME)


def write(out, dry=False, classes=None):
    pe = mtlib.PE(mtlib.LP1_EXE)
    blob, st = build(pe, classes or sorted(CLASSES))
    print("akrid think: %(pairs)d tables, %(functions)d functions, %(bytes)d bytes, %(relocs)d CALL relocations, "
          "%(conds)d conditions / %(cmds)d commands renumbered for LP2" % st)
    path = out_path(out)
    if dry:
        print("dry: would write %s" % path)
        return path
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if os.path.exists(path) and open(path, "rb").read() == blob:
        print("unchanged %s" % path)
        return path
    with lpcio.open(path, "wb") as f:
        f.write(blob)
    print("wrote %s" % path)
    return path


def main():
    ap = argparse.ArgumentParser(description="LP1 Akrid AI scripts -> lpc\\akrid\\akrid_think.bin")
    ap.add_argument("--out", default=GAME2, help="the game's nativePC\\lpc folder (writes <out>\\akrid\\akrid_think.bin)")
    ap.add_argument("--dry", action="store_true")
    ap.add_argument("--list", action="store_true", help="print the table pairs")
    a = ap.parse_args()
    if a.list:
        for cid in sorted(CLASSES):
            for what, t2, t1 in CLASSES[cid]:
                print("uAk%02X  %-40s LP2 %08X <- LP1 %08X" % (cid, what, t2, t1))
    write(a.out, a.dry)


if __name__ == "__main__":
    main()
