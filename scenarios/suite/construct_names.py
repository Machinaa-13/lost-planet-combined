"""Forge7 (2026-12-10): Construct prefab names and the library's prefab rows; partners in heat / cold zones
(notes/construct.md "Round 7"). Dev room, door + the fake pad: saving a selection opens the name field (typed name,
Enter); the same name again replaces the file and Ctrl+Z brings the old one back; the library renames a prefab
(pad Start -> name field) and deletes one only after asking (pad Y, then A), and undo / redo bring each back; a rename
onto another prefab's name is refused. In play-test a heat zone fills the AI partners' T-ENG too, a cold zone drains
it."""
import os

NAME = "construct: prefab names (name field), rename / delete in the library with undo; partners in heat / cold zones (dev room)"
NEEDS = "dev"
TAGS = ("construct",)
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
A_NAME = "Zorb Tower"    # unusual words: the library search finds only these
B_NAME = "Zorb Gate"
C_NAME = "Qix Arch"


def new_id(r):
    return int(r["new"].split()[0][1:])


def prefabs(s):
    return s.ok("construct", "status").get("prefabs", [])


def counts(s):   # name -> items
    return s.ok("construct", "status").get("prefab_items", {})


def press(s, buttons):
    s.ok("construct", "pad", buttons, 0, 0, 0, 0, 0, 0, 0.12)
    s.sleep(0.5)


def partners(s):
    return [h for h in s.ok("construct", "humans")["humans"] if h["line"] == 13 and not h["me"]]


def run(s):
    s.ok("construct", "enable")
    s.cleanups.append(lambda: s.call("construct", "off"))
    s.cleanups.append(lambda: s.call("construct", "new"))
    pdir = os.path.join(ROOT, "game", s.copy, "nativePC", "lpc", "construct", "prefabs")

    def gone():
        for n in (A_NAME, B_NAME, C_NAME):
            f = os.path.join(pdir, n + ".json")
            if os.path.exists(f):
                os.remove(f)
    gone()
    s.cleanups.append(gone)
    s.party(True)
    s.ok("construct", "new")
    s.ok("construct", "edit")

    # --- the name field: Ctrl+G / LB+Y opens it with "Prefab N"; typed name + Enter saves under that name
    a = new_id(s.ok("construct", "place", "platform", 0, 0, 1000, 0))
    b = new_id(s.ok("construct", "place", "platform", 400, 0, 1000, 0))
    s.ok("construct", "select", a, b)
    s.ok("construct", "namefield", "save")
    st = s.ok("construct", "status")
    s.check("saving a selection opens the name field first", st.get("namefield") == "save", namefield=st.get("namefield"))
    s.ok("construct", "namefield", "type", A_NAME)
    s.sleep(0.3)
    s.ok("construct", "namefield", "enter")
    s.sleep(0.6)
    st = s.ok("construct", "status")
    s.check("Enter saves it under the typed name (and closes the field)", A_NAME in st.get("prefabs", []) and not st.get("namefield")
            and os.path.exists(os.path.join(pdir, A_NAME + ".json")), prefabs=st.get("prefabs"), namefield=st.get("namefield"))
    n0 = len(prefabs(s))
    s.ok("construct", "namefield", "save")
    s.ok("construct", "namefield", "cancel")
    s.sleep(0.5)
    st = s.ok("construct", "status")
    s.check("Esc closes it and saves nothing", not st.get("namefield") and len(st.get("prefabs", [])) == n0, namefield=st.get("namefield"), was=n0)

    # the same name again replaces it; undo brings the old one back
    c = new_id(s.ok("construct", "place", "platform", 800, 0, 1000, 0))
    s.ok("construct", "select", a, b, c)
    s.ok("construct", "prefab", "save", *A_NAME.split())
    s.check("the same name again replaces it (3 items now)", counts(s).get(A_NAME) == 3, counts=counts(s))
    s.ok("construct", "undo")
    s.check("undo brings the old one back (2 items)", counts(s).get(A_NAME) == 2, counts=counts(s))
    s.ok("construct", "select", "none")

    # --- library: Start on a prefab row renames it (name field), undo / redo
    s.ok("construct", "library", "on", "zorb")
    s.sleep(0.6)
    press(s, "start")
    st = s.ok("construct", "status")
    s.check("Start (F2) on a prefab row opens the name field to rename it", st.get("namefield") == "rename", namefield=st.get("namefield"))
    s.ok("construct", "namefield", "type", B_NAME)
    s.sleep(0.3)
    s.ok("construct", "namefield", "enter")
    s.sleep(0.6)
    ps = prefabs(s)
    s.check("renamed: the new name, the old one gone, the file follows", B_NAME in ps and A_NAME not in ps and
            os.path.exists(os.path.join(pdir, B_NAME + ".json")) and not os.path.exists(os.path.join(pdir, A_NAME + ".json")), prefabs=ps)
    with open(os.path.join(pdir, B_NAME + ".json"), encoding="utf-8") as f:
        s.check("the name inside the file follows too", '"name": "%s"' % B_NAME in f.read())
    s.ok("construct", "undo")
    ps = prefabs(s)
    s.check("undo: the old name back", A_NAME in ps and B_NAME not in ps, prefabs=ps)
    s.ok("construct", "redo")
    s.check("redo: renamed again", B_NAME in prefabs(s))

    # a rename onto another prefab's name is refused
    s.ok("construct", "select", a)
    s.ok("construct", "prefab", "save", *C_NAME.split())
    r = s.call("construct", "prefab", "rename", *(B_NAME.split() + ["to"] + C_NAME.lower().split()))
    s.check("rename onto another prefab's name is refused (with the reason)", not r.get("ok") and "already" in str(r.get("error")), r=r)
    s.ok("construct", "select", "none")

    # --- library: Y asks first, B keeps it, Y then A deletes; undo brings it back with its items
    s.ok("construct", "library", "off")
    s.sleep(0.3)   # the panel sees itself closed (its search starts empty again)
    s.ok("construct", "library", "on", "zorb")
    s.sleep(0.6)
    press(s, "y")
    press(s, "b")
    s.check("Y asks first; B keeps it", B_NAME in prefabs(s) and s.ok("construct", "status").get("panel") == "library")
    press(s, "y")
    press(s, "a")
    ps = prefabs(s)
    s.check("Y then A deletes it (the library stays open)", B_NAME not in ps and not os.path.exists(os.path.join(pdir, B_NAME + ".json"))
            and s.ok("construct", "status").get("panel") == "library", prefabs=ps)
    s.ok("construct", "library", "off")
    s.ok("construct", "undo")
    s.check("undo brings it back, items and all", counts(s).get(B_NAME) == 2, counts=counts(s))
    s.ok("construct", "prefab", "delete", *C_NAME.split())
    s.check("door: prefab delete takes names with spaces", C_NAME not in prefabs(s))

    # --- heat / cold zones work on the AI partners too
    s.ok("construct", "new")
    s.ok("construct", "place", "spawn", 0, 0, 0, 0)
    z = new_id(s.ok("construct", "place", "heatzone", 0, 0, 0, 0))
    for k, v in (("width", 1600), ("depth", 1600), ("rate", 300)):
        s.ok("construct", "prop", z, k, v)
    s.ok("construct", "play", "nobake")
    s.sleep(1.5)
    st = s.ok("construct", "status")
    m0 = st.get("teng_partners") or []
    s.sleep(1.5)
    m1 = s.ok("construct", "status").get("teng_partners") or []
    s.check("partners at the start are in the heat zone (status lists them)", len(m0) >= 1 and all(m["rate"] == 300 for m in m0),
            partners=m0, n=len(partners(s)))
    if m0 and m1:
        t0 = {m["unit"]: m["teng"] for m in m0}
        up = [m["teng"] - t0[m["unit"]] for m in m1 if m["unit"] in t0]
        s.number("partner_heat_gain", round(max(up) if up else 0), "T-ENG")
        s.check("their T-ENG goes up (or is full)", up and all(d > 100 or m["teng"] >= 9999 for d, m in zip(up, m1)), gain=up, now=m1)
    s.ok("construct", "edit")
    s.ok("construct", "delete", z)
    z = new_id(s.ok("construct", "place", "coldzone", 0, 0, 0, 0))
    for k, v in (("width", 1600), ("depth", 1600), ("rate", 200)):
        s.ok("construct", "prop", z, k, v)
    s.ok("construct", "play", "nobake")
    s.sleep(1.0)
    m0 = s.ok("construct", "status").get("teng_partners") or []
    s.sleep(2.0)
    m1 = s.ok("construct", "status").get("teng_partners") or []
    if m0 and m1:
        t0 = {m["unit"]: m["teng"] for m in m0}
        down = [t0[m["unit"]] - m["teng"] for m in m1 if m["unit"] in t0]
        s.number("partner_cold_drain", round(max(down) if down else 0), "T-ENG")
        s.check("a cold zone drains theirs (about 400 in 2 s, or down to 0)", down and all(250 < d < 520 or m["teng"] <= 0 for d, m in zip(down, m1)),
                drain=down, now=m1)
    else:
        s.check("partners are in the cold zone", False, before=m0, after=m1)
    s.ok("construct", "edit")
