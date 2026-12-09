r"""LP1's mission start loadout as data for lp1\lp1_loadout.cpp (Loadout1, 2026-12-08; parity m01-PF15).

    python lp1_loadout.py [--exe <LostPlanetDX10.exe>] [--out <game>\nativePC\lpc] [--dry]   -> lpc\lp1_loadout.ini

Read from LP1's own code and data (LostPlanetDX10.exe 1.004, the copy in source-files\LP1):
- The start set = the per-player record cPlayer::PlInfo as cMissionBase::start 0x009CF8F0 resets it (0x009AC4B0, a
  straight run of `mov [ecx+d], imm` stores): +0x08 body, +0x0C + 4 n = weapon slot n (type id = category << 24 |
  model << 16 | sub << 8 | variant), +0x2C a VS and +0x30 + 4 n its slots. LP1 1.004: body uHm00, slot 0 uWp01 (MG),
  slot 1 uWp08 variant 4 (hand grenades), slot 6 uWp00 (anchor).
- Per-stage changes = createStage 0x009ADAA0 -> 0x009AC740 (a `cmp ax, stage` chain, each branch a run of stores),
  skipped on a continue: s223 clears slot 1 (Mission 0 has no grenades); s222 / s224 start in a VS uVs08 (two uWp41),
  s621 / s622 in a uVs07.
- Rounds: a new weapon takes its parameter row's start count (FUN_008430f0: carried = param +0x30, magazine =
  min(param +0x32, carried); param +0x34 = maximum, < 0 = infinite); the offline row is the first of the class's
  three (online +0x4C, enemy-held +0x98). Rows: uWp01 0x00CAF678 (newInstance 0x0084D992 pushes it), uWp08 variant 4
  0x00CB0440 (uWp08::vfunc_382 0x00850F40 picks the row by variant), variant 0 0x00CB0188, uWp00 / uWp41 no count.
- Not data in LP1 (code; the DLL follows it): the record is stored from your character at every stage end
  (cStageBase::vfunc_07 -> 0x009AC500) and copied into the continue snapshot at every continue point (0x00669430 ->
  0x009A7000); Retry / Continue restore that snapshot (0x00668370 / 0x00668410 -> 0x009A3880).

LP2 twins (the classes ours gives on LP1 stages, notes\engine\weapons.md "LP1 weapons in LP2"): uWp01 -> uWp30,
uWp08 -> uWp15 (LP2 has no grenade uWp08 pickup / throw path: Drops / Pickup), uWp00 -> uWp00, uWp41 -> uWp41.
Output: an ini, numbers only (no Capcom bytes)."""
import argparse, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402

EXE = mtlib.LP1_EXE
RESET = 0x009AC4B0      # PlInfo reset (cMissionBase::start, cChapter0E::vfunc_06)
SPECIAL = 0x009AC740    # stage specials (createStage)
# LP1 type id -> (param row VA or None, expected name in the row, LP2 twin type id, LP1 class)
ROWS = {
    0x04010000: (0x00CAF678, b"Machine-Gun", 0x04300000, "uWp01"),
    0x04080004: (0x00CB0440, b"H-Grenade", 0x04150000, "uWp08"),
    0x04080000: (0x00CB0188, b"", 0x04150000, "uWp08"),
    0x04000000: (None, None, 0x04000000, "uWp00"),
    0x04410000: (None, None, 0x04410000, "uWp41"),
}
CHECK_PUSH = (0x0084D992, 0x00CAF678)   # uWp01::MyDTI::newInstance: push <row> before call 0x008430F0


def run_stores(pe, va, base_reg, limit=0x200):
    """Emulate a straight run of PlInfo stores from va (registers EAX / ECX as values). Returns ({offset: value},
    end va). base_reg: 1 = [ECX+d8] (0x41 / 0x49 modrm), 6 = [ESI+d8] (0x46 / 0x4E)."""
    d = pe.raw(va, limit)
    regs = {"eax": None, "ecx": None}
    out = {}
    i = 0
    while i < len(d):
        b = d[i]
        if b == 0x33 and d[i + 1] == 0xC0:                     # xor eax, eax
            regs["eax"] = 0; i += 2
        elif b == 0xB9:                                          # mov ecx, imm32
            regs["ecx"] = struct.unpack_from("<I", d, i + 1)[0]; i += 5
        elif b == 0xC6 and d[i + 1] & 7 == base_reg and d[i + 1] >> 6 == 1:   # mov byte [r+d8], imm8
            out[("b", d[i + 2])] = d[i + 3]; i += 4
        elif b == 0xC7 and d[i + 1] & 7 == base_reg and d[i + 1] >> 6 == 1:   # mov dword [r+d8], imm32
            out[d[i + 2]] = struct.unpack_from("<I", d, i + 3)[0]; i += 7
        elif b == 0x89 and d[i + 1] >> 6 == 1 and d[i + 1] & 7 == base_reg:  # mov [r+d8], eax / ecx
            src = (d[i + 1] >> 3) & 7
            out[d[i + 2]] = regs["eax"] if src == 0 else regs["ecx"] if src == 1 else None
            i += 3
        elif b == 0xF3 and d[i + 1] == 0x0F:                     # cvtsi2ss / movss (T-ENG / life floats): skip
            i += 8 if d[i + 3] == 0x05 else 5
        elif b == 0x0F and d[i + 1] == 0x57:                     # xorps
            i += 3
        elif b in (0xC3, 0xC2, 0x5E):                           # ret / ret n / pop esi: end of the run
            return out, va + i
        else:
            raise ValueError("unexpected opcode %02X at 0x%08X" % (b, va + i))
    return out, va + i


def specials(pe):
    """{stage code: {offset: value}} from 0x009AC740's cmp-ax chain"""
    d = pe.raw(SPECIAL, 0x110)
    i, targets = 0, {}
    cond = []
    while i < len(d):
        if d[i:i + 2] == b"\x66\x3D":                           # cmp ax, imm16
            cond.append(struct.unpack_from("<H", d, i + 2)[0]); i += 4
        elif d[i] in (0x74, 0x75):                               # jz / jnz rel8
            dest = SPECIAL + i + 2 + struct.unpack_from("<b", d, i + 1)[0]
            code = cond[-1]
            if d[i] == 0x74:
                targets[code] = dest
            else:                                                # jnz past the block: the block follows
                targets[code] = SPECIAL + i + 2
            i += 2
            if d[i - 2] == 0x75:
                break
        elif d[i:i + 2] == b"\x0F\x85":                         # jnz rel32: the next block belongs to the last cmp
            targets[cond[-1]] = SPECIAL + i + 6
            break
        else:
            i += 1
    return {code: run_stores(pe, va, 6)[0] for code, va in targets.items()}


def plinfo_slots(stores):
    """PlInfo offsets -> body / slots / vs (PlInfo layout as 0x009AC4B0 / 0x009AC500)"""
    r = {}
    for off, v in stores.items():
        if isinstance(off, tuple):
            continue
        if off == 0x08:
            r["Body"] = v
        elif 0x0C <= off < 0x2C:
            r["Slot%d" % ((off - 0x0C) // 4)] = v
        elif off == 0x2C:
            r["Vs"] = v
        elif 0x30 <= off < 0x50:
            r["VsSlot%d" % ((off - 0x30) // 4)] = v
    return r


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=EXE)
    ap.add_argument("--out", default=os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc"))
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    pe = mtlib.PE(a.exe)
    if pe.u32(CHECK_PUSH[0] + 1) != CHECK_PUSH[1] or pe.raw(CHECK_PUSH[0], 1) != b"\x68":
        sys.exit("LostPlanetDX10.exe: uWp01 newInstance doesn't push 0x%08X at 0x%08X (not LP1 1.004?)" % (CHECK_PUSH[1], CHECK_PUSH[0]))
    start, _ = run_stores(pe, RESET, 1)
    if start.get(("b", 7)) != 1:
        sys.exit("0x%08X: no 'fresh' byte store (+7 = 1): not the PlInfo reset" % RESET)
    st = plinfo_slots(start)
    sp = specials(pe)
    lines = ["; LP1's mission start loadout (generated by work\\lp1-port\\lp1_loadout.py from LostPlanetDX10.exe; Loadout1",
             "; 2026-12-08). Type ids = category << 24 | model << 16 | sub << 8 | variant. Read by dll\\src\\lp1\\lp1_loadout.cpp.",
             "[Start]", "; cMissionBase::start -> cPlayer::PlInfo reset 0x%08X (0 = empty slot)" % RESET]
    for k in ["Body"] + ["Slot%d" % n for n in range(8)] + ["Vs"]:
        lines.append("%s=%08X" % (k, st.get(k, 0)))
    lines += ["", "[Weapons]", "; LP1 type = LP2 twin, start rounds, magazine, maximum (offline parameter row; -1 = no count / infinite), LP1 class"]
    for tid, (row, name, twin, cls) in sorted(ROWS.items()):
        if row is None:
            lines.append("%08X=%08X,-1,-1,-1,%s" % (tid, twin, cls))
            continue
        raw = pe.raw(row, 0x40)
        if name and name not in raw:
            sys.exit("0x%08X: parameter row of %08X doesn't name %r" % (row, tid, name))
        start_n, mag, mx = struct.unpack_from("<hhh", raw, 0x30)
        carried = -1 if mx < 0 else start_n
        mag = mag if carried < 0 else min(mag, carried)
        lines.append("%08X=%08X,%d,%d,%d,%s" % (tid, twin, carried, mag, mx, cls))
    for code in sorted(sp):
        lines += ["", "[Stage s%03X]" % code, "; createStage 0x009ADAA0 -> 0x%08X (not on a continue)" % SPECIAL]
        for k, v in sorted(plinfo_slots(sp[code]).items()):
            lines.append("%s=%08X" % (k, v))
    text = "\n".join(lines) + "\n"
    print(text)
    if not a.dry:
        os.makedirs(a.out, exist_ok=True)
        p = os.path.join(a.out, "lp1_loadout.ini")
        tmp = p + ".tmp"
        with open(tmp, "w", newline="\r\n") as f:   # a new file + replace: a test copy's hard-linked old one stays untouched
            f.write(text)
        os.replace(tmp, p)
        print("wrote", p)


if __name__ == "__main__":
    main()
