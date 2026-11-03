"""LP1 real-time event scripts and s223 NPC think scripts -> lpc\\lp1_events.json for the DLL (Script, 2026-11-02).

python lp1_events.py [--out <game>\\nativePC\\lpc] [--dry] [--list]

Reads LP1's program (source-files\\LP1\\LostPlanetDX10.exe, read-only) and writes ONE generated file,
game\\LP2\\nativePC\\lpc\\lp1_events.json (not in git). The DLL (work\\dll\\src\\lp1\\lp1_events.cpp) runs it.
--list prints the decoded scripts (for notes / review) instead of only a summary.

What is in it (LP1 addresses; notes\\lp1-missions.md "Mission scripting (Script, 2026-11-02)"):
  * "rt": uRealEventCtrl bytecode (dispatcher 0x006A9450). Tables: kind 0 0x00C6904C (12), kind 1 0x00C69080 (24,
    one-shot via sPlanetMain mBulletSetFlag), kind 2 0x00C6907C, 3 0x00C690DC, 4 0x00C690E0 (2 each; FUN_00655000).
    Commands are variable length (1..7 dwords: op + args, see RT_LEN); every instruction reachable from a table entry
    (jumps, calls, branches, context starts) is decoded into "code" keyed by its address.
    Stage starts: cScr223's load (0x009C5FD0) starts kind 0 no 8 (0x00CBB4C0) on every s223 load.
  * "npc": cThinkScript bytecode (step 0x006CFBD0, operand fetch 0x006CF670) for s223's squad: the leader uHm04
    (cThinkNpcHm04, 0x006E05C0 -> 0x00C71DF8) and the six uHm41 roles (cThinkNpcHm41 0x006E1210: unit +0xB88 = 0 ->
    0x00C74078.., 1 -> 0x00C721EC..; role = unit +0x11DC = ObjSet userData[6]). Each function is decoded
    structurally (IF/ELSE/ENDIF, WHILE/UNTIL/WEND, REPEAT, SWITCH/CASE, TIMELOOP) with each opener's matching end
    index, so the DLL can run it without LP1's state machine.
  * "tables": the move / look / warp point tables those scripts index (cmd 0x80..0x83 uHm41, 0/1/2/8 cThinkNpc).
  * "units": which s223 ObjSet record runs which NPC script (from m00_s220.arc's ObjSet).
"""
import argparse, json, os, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mtlib  # noqa: E402

GAME_LPC = os.path.join(mtlib.ROOT, "game", "LP2", "nativePC", "lpc")

# ---------------------------------------------------------------- real-time events (uRealEventCtrl)
RT_TABLES = {0: (0x00C6904C, 12), 1: (0x00C69080, 24), 2: (0x00C6907C, 2), 3: (0x00C690DC, 2), 4: (0x00C690E0, 2)}
RT_STAGE_START = {"s223": [0x00CBB4C0]}          # cScr223 load 0x009C5FD0 (FUN_006A8ED0(&DAT_00CBB4C0))
RT_DEMO_NAMES = 0x00C6901C                       # op 2: "event\\dXXxXX" puppet demo names (12)
# op -> dwords incl. the op (from each handler's pc advance in 0x006A7C00..0x006A93A0)
RT_LEN = {0: 1, 1: 2, 2: 2, 3: 5, 4: 4, 5: 4, 6: 4, 7: 4, 8: 4, 9: 4, 0xA: 4, 0xB: 2, 0xC: 2, 0xD: 1, 0xE: 2, 0xF: 3,
          0x10: 2, 0x11: 2, 0x12: 2, 0x13: 3, 0x14: 4, 0x15: 4, 0x16: 6, 0x17: 7, 0x18: 2, 0x19: 5, 0x1A: 2, 0x1B: 1,
          0x1C: 3, 0x1D: 2, 0x1E: 1, 0x1F: 1, 0x20: 1, 0x21: 2}
RT_NAME = {0: "end", 1: "waitFrames", 2: "puppetDemo", 3: "bindRecord", 4: "bindHm", 5: "bindVs", 6: "bindAk",
           7: "bindWp", 8: "bindOm", 9: "bindPlayerVs", 0xA: "flagOp", 0xB: "jump", 0xC: "call", 0xD: "ret", 0xE: "nop",
           0xF: "startCtx", 0x10: "stopCtx", 0x11: "pauseCtx", 0x12: "resumeCtx", 0x13: "setThink", 0x14: "flagTest",
           0x15: "branch", 0x16: "vibration", 0x17: "shakeAt", 0x18: "effect", 0x19: "teleportPlayer",
           0x1A: "playerVsOp", 0x1B: "quake", 0x1C: "sound", 0x1D: "killGroup", 0x1E: "playerOutOfVs",
           0x1F: "waitDemo", 0x20: "testPlayerVs", 0x21: "waitTime"}

# ---------------------------------------------------------------- cThinkScript (NPC brains)
NPC_L1 = {0, 3, 4, 7, 0xC, 0xE, 0xF, 0x11, 0x12, 0x14, 0x1A, 0x1C, 0x1E, 0x24}
NPC_L2 = {8, 9, 0xA, 0xD, 0x10, 0x13, 0x19, 0x1B, 0x1D, 0x1F, 0x20, 0x23}
NPC_L3 = {0xB, 0x15, 0x16, 0x17, 0x18, 0x21, 0x22}
NPC_COND = {1, 2, 5, 6}   # op cond b [c when 0x70000003 <= cond <= 0x70000008]
NPC_NAME = {0: "END", 1: "IF", 2: "IFNOT", 3: "ELSE", 4: "ENDIF", 5: "WHILE", 6: "UNTIL", 7: "WEND", 8: "WAITF",
            9: "ACT", 0xA: "ACTW", 0xB: "CMD", 0xC: "NOP0C", 0xD: "CALL", 0xE: "RET", 0xF: "RESET", 0x10: "REPEAT",
            0x11: "ENDREP", 0x12: "BREAK", 0x13: "WAITF2", 0x14: "RESTART", 0x15: "REG=", 0x16: "REGRND",
            0x17: "REG+", 0x18: "REG-", 0x19: "SWITCH", 0x1A: "ENDSW", 0x1B: "CASE", 0x1C: "DEFAULT", 0x1D: "NOP1D",
            0x1E: "CONTINUE", 0x1F: "WAITT", 0x20: "WAITT2", 0x21: "REG+DT", 0x22: "REG-DT", 0x23: "TIMELOOP",
            0x24: "ENDTL"}
NPC_ROOTS = {  # name -> entry
    "leader": 0x00C71DF8,                                                     # cThinkNpcHm04 (0x006E05C0)
    "hm41:0:1": 0x00C74078, "hm41:0:2": 0x00C740D0, "hm41:0:3": 0x00C74128,   # cThinkNpcHm41 0x006E1210, +0xB88 = 0
    "hm41:0:4": 0x00C74180, "hm41:0:5": 0x00C741D8, "hm41:0:6": 0x00C74230,
    "hm41:1:1": 0x00C721EC, "hm41:1:2": 0x00C7231C, "hm41:1:3": 0x00C723C4,   # +0xB88 = 1
    "hm41:1:4": 0x00C72544, "hm41:1:5": 0x00C726C4, "hm41:1:6": 0x00C7287C,
}
NPC_TABLES = {  # name: (address, entry bytes, count) ; floats
    "hm41_warp": (0x00C74290, 32, 11),   # cmd 0x80: unit pos = xyz, yaw degrees at +0x10 (0x006E1410 case 0)
    "hm41_move": (0x00C743F0, 16, 69),   # cmd 0x81: unit +0xC80 move target
    "hm41_look": (0x00C74840, 16, 1),    # cmd 0x82: +0xD20 look target
    "hm41_look2": (0x00C74850, 16, 1),   # cmd 0x83: +0xD50 and +0xD20
    "npc_warp": (0x00C71EB0, 16, 6),     # cmd 0 (cThinkNpc 0x006E0660): unit pos
    "npc_move": (0x00C71F10, 16, 36),    # cmd 1: +0xC80 move target
    "npc_look": (0x00C72150, 16, 3),     # cmd 2: +0xD20 look target
    "npc_look8": (0x00C72180, 16, 1),    # cmd 8: look (FUN_006D6DF0)
}


def h(a):
    return "0x%08X" % a


def decode_rt(pe):
    code, missing, entries = {}, set(), {}
    todo = []
    for kind, (base, n) in RT_TABLES.items():
        for i in range(n):
            a = pe.u32(base + 4 * i)
            entries["%d:%d" % (kind, i)] = h(a)
            todo.append(a)
    for st, lst in RT_STAGE_START.items():
        todo += lst
    while todo:
        a = todo.pop()
        while True:
            if h(a) in code:
                break
            op = pe.u32(a)
            if op is None:
                missing.add(h(a))
                break
            n = RT_LEN.get(op)
            if n is None:
                code[h(a)] = {"op": op, "name": "unknown", "args": []}
                break
            args = [pe.u32(a + 4 * k) for k in range(1, n)]
            code[h(a)] = {"op": op, "name": RT_NAME[op], "args": args, "next": h(a + 4 * n)}
            if op == 0xB:
                todo.append(args[0]); break
            if op == 0xC:
                todo.append(args[0])
            if op == 0x15:
                todo.append(args[2] if args[1] == 0 else a + args[2] * 4)
            if op == 0xF:
                todo.append(args[1])
            if op in (0, 0xD):
                break
            a += 4 * n
    demos = [pe.cstr(pe.u32(RT_DEMO_NAMES + 4 * i)) for i in range(12)]
    return {"tables": {str(k): [entries["%d:%d" % (k, i)] for i in range(n)] for k, (b, n) in RT_TABLES.items()},
            "stage_start": {s: [h(x) for x in l] for s, l in RT_STAGE_START.items()},
            "demos": demos, "code": code, "missing": sorted(missing)}


def npc_insn(pe, a):
    op = pe.u32(a)
    if op in NPC_L1:
        return op, [], 1
    if op in NPC_L2:
        return op, [pe.u32(a + 4)], 2
    if op in NPC_L3:
        return op, [pe.u32(a + 4), pe.u32(a + 8)], 3
    if op in NPC_COND:
        c = pe.u32(a + 4)
        if 0x70000003 <= c <= 0x70000008:
            return op, [c, pe.u32(a + 8), pe.u32(a + 12)], 4
        return op, [c, pe.u32(a + 8)], 3
    return op, None, 0


def decode_npc_func(pe, a0):
    """One function: linear from its entry to the RET / END that closes it (block depth 0)."""
    ins, depth, a = [], 0, a0
    for _ in range(4000):
        op, args, n = npc_insn(pe, a)
        if args is None:
            raise ValueError("npc %s: unknown op %X at %s" % (h(a0), op, h(a)))
        ins.append({"addr": a, "op": op, "args": args, "end": -1})
        if op in (3, 4, 7, 0x11, 0x1A, 0x24):
            depth -= 1
        if op in (1, 2, 3, 5, 6, 0x10, 0x19, 0x23):
            depth += 1
        a += 4 * n
        if op in (0, 0xE) and depth <= 0:
            break
    # block matching: opener -> index of its closer (IF -> ELSE or ENDIF, ELSE -> ENDIF, loops -> WEND/ENDREP/ENDTL,
    # SWITCH -> ENDSW, CASE / DEFAULT -> next CASE / DEFAULT / ENDSW of the same switch)
    stack = []
    for i, x in enumerate(ins):
        op = x["op"]
        if op in (1, 2, 5, 6, 0x10, 0x19, 0x23):
            stack.append(i)
        elif op == 3:
            j = stack.pop(); ins[j]["end"] = i; stack.append(i)
        elif op in (4, 7, 0x11, 0x24):
            if stack:
                ins[stack.pop()]["end"] = i
        elif op in (0x1B, 0x1C):
            if stack and ins[stack[-1]]["op"] in (0x1B, 0x1C):
                ins[stack.pop()]["end"] = i
            stack.append(i)
        elif op == 0x1A:
            if stack and ins[stack[-1]]["op"] in (0x1B, 0x1C):
                ins[stack.pop()]["end"] = i
            if stack:
                ins[stack.pop()]["end"] = i
    return ins


def decode_npc(pe):
    funcs, todo = {}, list(NPC_ROOTS.values())
    while todo:
        a = todo.pop()
        if h(a) in funcs:
            continue
        ins = decode_npc_func(pe, a)
        funcs[h(a)] = [{"a": h(x["addr"]), "op": x["op"], "args": x["args"], "end": x["end"]} for x in ins]
        todo += [x["args"][0] for x in ins if x["op"] == 0xD]
    tables = {}
    for name, (base, size, n) in NPC_TABLES.items():
        tables[name] = [[round(v, 3) for v in struct.unpack("<%df" % (size // 4), pe.raw(base + size * i, size))]
                        for i in range(n)]
    return {"roots": {k: h(v) for k, v in NPC_ROOTS.items()}, "funcs": funcs, "tables": tables}


def s223_units():
    """s223's squad records (m00_s220.arc ObjSet) -> script root. Mode (LP1 unit +0xB88) is not in the record we
    know of; groups 50 / 90 are the first half (mode 0), group 100 wakes on 13/10 after demo 9 (mode 1)."""
    import lp1_osf
    a = mtlib.Arc(os.path.join(lp1_osf.SRC1, "m00_s220.arc"))
    out = []
    for e in a.entries:
        if e.type != mtlib.lp1_type_id("rObjSet"):
            continue
        for r in lp1_osf.read_lp1_osf(e.data)["Hm"]:
            if r["think"] not in (0x19014100, 0x19010400) or r["group"] == 0:
                continue
            role = r["userData"][6]
            if r["think"] == 0x19010400:
                root = "leader"
            else:
                root = "hm41:%d:%d" % (1 if r["group"] >= 100 else 0, role)
            out.append({"record": r["id"], "index": r["index"], "group": r["group"], "member": role,
                        "cls": lp1_osf.name_of(r["cls"]), "script": root, "pos": [round(x) for x in r["pos"]]})
        break
    return out


def listing(j):
    lines = ["# real-time events"]
    for k, l in j["rt"]["tables"].items():
        lines.append("kind %s: %s" % (k, " ".join(l)))
    for a in sorted(j["rt"]["code"]):
        c = j["rt"]["code"][a]
        lines.append("%s  %-14s %s" % (a, c["name"], " ".join("%X" % x for x in c["args"])))
    lines.append("# npc functions")
    for f, ins in sorted(j["npc"]["funcs"].items()):
        lines.append("== %s" % f)
        d = 0
        for x in ins:
            if x["op"] in (3, 4, 7, 0x11, 0x1A, 0x24, 0x1B, 0x1C) and d > 0:
                d -= 1
            lines.append("%s %s%s %s" % (x["a"], "  " * d, NPC_NAME[x["op"]], " ".join("%X" % v for v in x["args"])))
            if x["op"] in (1, 2, 3, 5, 6, 0x10, 0x19, 0x1B, 0x1C, 0x23):
                d += 1
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=GAME_LPC)
    ap.add_argument("--dry", action="store_true")
    ap.add_argument("--list", action="store_true")
    a = ap.parse_args()
    pe = mtlib.PE(mtlib.LP1_EXE)
    j = {"generated_by": "work\\lp1-port\\lp1_events.py (Script, 2026-11-02)",
         "source": "LostPlanetDX10.exe (LP1, read-only)",
         "note": "LP1 addresses. rt = uRealEventCtrl bytecode; npc = cThinkScript bytecode of s223's squad brains.",
         "rt": decode_rt(pe), "npc": decode_npc(pe), "units": {"s223": s223_units()}}
    if a.list:
        print(listing(j))
    print("rt: %d instructions, %d missing targets %s; npc: %d functions, %d instructions; s223 units %d" % (
        len(j["rt"]["code"]), len(j["rt"]["missing"]), j["rt"]["missing"], len(j["npc"]["funcs"]),
        sum(len(v) for v in j["npc"]["funcs"].values()), len(j["units"]["s223"])))
    if a.dry:
        return
    p = os.path.join(a.out, "lp1_events.json")
    os.makedirs(a.out, exist_ok=True)
    with open(p + ".tmp", "wb") as f:
        f.write(json.dumps(j, indent=0).encode("utf-8"))
    os.replace(p + ".tmp", p)
    print("wrote", p)


if __name__ == "__main__":
    main()
