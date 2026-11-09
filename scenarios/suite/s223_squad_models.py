r"""Props2 2026-11-08 (Mirror's final audit #8): s223's squad with LP1's own classes. The leader is LP2's own uHm04
(LP1's leader class, lp1_squad.py LP1_LEADER) drawn with LP1's hm44 (Kin's lpc\char\hm44\hm44_full through the squad
table), the squad's grenades stay LP1's uWp08 (lp1_squadlook.cpp: LP2's spawner would make them uWp15), and LP1's uVs08
stands in as LP2's uVs00 (vs08 is vs00's variant; it was uVs04). Needs lpc\s223\squad + ak10 from the Props2
lp1_squad.py / lp1_ak10.py run and the Props2 DLL."""
NAME = "s223 squad: uHm04 leader (LP1 hm44 model), uWp08 grenades, uVs08 as uVs00"
NEEDS = None
TAGS = ("lp1", "mission", "squad", "props2")
XFAIL = None


def model_path(s, addr):
    m = s.read("@0x%X:u32" % (addr + 0xE0))
    b = b""
    for i in range(0, 48, 4):
        b += int(s.read("@0x%X:u32" % (m + 4 + i))).to_bytes(4, "little")
    return b.split(b"\0")[0].decode("latin1")


def run(s):
    s.warp("lp1 223")
    s.wait_frames(30)
    # Props2 2026-11-08 (evening): the leader is found through the squad runtime, not at his LP1 record: Gait's
    # LP1 walk-on (lp1_events.cpp) moves him from (18182, 8, -49262) right after the stage start
    sq0 = s.ok("mission", "squad")
    lm0 = [m for m in sq0.get("members", []) if m.get("leader")]
    addr = int(lm0[0]["unit"], 16) if lm0 and lm0[0].get("unit") else 0
    typ = s.read("@0x%X:u32" % (addr + 0x1C)) if addr else 0
    s.check("the squad's leader is a uHm04 (LP1's class)", (int(typ) & 0xFFFF0000) == 0x01040000, type="0x%08X" % int(typ))
    if addr:
        p = model_path(s, addr)
        s.check("leader draws LP1's hm44 (lpc\\char\\hm44\\hm44_full)", p.lower() == "lpc\\char\\hm44\\hm44_full", model=p)
    sq = s.ok("mission", "squad")
    lm = [m for m in sq.get("members", []) if m.get("leader")]
    s.check("the squad runtime binds the leader (present, LP1 group 50)", bool(lm) and lm[0].get("present") and lm[0].get("group") == 50,
            leader=lm[:1])
    wp = s.units("--class", "uWp*", "--limit", "0")
    n08 = len([u for u in wp if u["class"] == "uWp08"])
    s.number("uWp08", n08)
    s.check("13 squad grenades are LP1's uWp08 (not uWp15)", n08 >= 13, uWp08=n08)
    vs = s.units("--class", "uVs*", "--limit", "0")
    at = [u for u in vs if abs(u["pos"][0] - 236) < 100 and abs(u["pos"][2] + 54715) < 100]
    s.check("LP1's uVs08 spot (236, 2198, -54715) holds a uVs00 (vs08 = vs00's variant)", len(at) == 1 and at[0]["class"] == "uVs00",
            got=[u["class"] for u in at])
    vsm = [m for m in sq.get("members", []) if m.get("vs")]
    s.check("both squad VS are manned (pilot present)", len(vsm) == 2 and all(m.get("pilot") not in (None, "00000000") for m in vsm),
            vs=[(m.get("id"), m.get("pilot")) for m in vsm])
