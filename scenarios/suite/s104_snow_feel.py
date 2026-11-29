"""SnowFeel (2026-11-28): LP1's snow on Wayne and the snow kicked up by steps / jumps / landings / rolls on s104
(Chris: "the snow when walking around ... should look more snowy? ... shouldn't Wayne have snow on his character model").
src\\lp1\\lp1_snowfeel.cpp, notes\\engine\\effects.md "Snow kicked up and snow on Wayne (SnowFeel)".
Checks at the s104 start (LP1: it snows on you there, so Wayne's snow counter rises ~2.7 per second from 0):
- the counter rises in the falling snow (LP1 measured in real LP1 on LP1r: 60 -> 69 -> 79 in 3.6 s steps);
- Wayne's four part models are found with the snow-layer material (lp1_char.py kept hm00-06), and the layer shows
  (pixels on Wayne change between counter 0 and 255 from a fixed free camera, time paused);
- walking puts LP1 step puffs on the real foot contacts, a jump / landing / roll spawn theirs, none fail.
Needs: lp1_char.py build (Wayne's parts with the layer) + lp1_effects.py --stage s104 (lpc\\fx\\unit\\*_snow.efl)."""
import os, sys
NAME = "LP1 snow on Wayne and kicked-up snow (s104)"
NEEDS = "lp1 104"
TAGS = ("lp1", "fx", "snowfx")
XFAIL = None

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "lp1-port"))
import lp1_lookimg as I   # pure-Python PNG reader (320x180, luma)


def status(s):
    return s.ok("snowfeel", "status")


def run(s):
    st = status(s)
    if not st.get("loaded"):
        s.check("snowfeel loaded on s104 ([LP1Test] SnowFeel=1)", False, status=st)
        return
    s.party(False); s.cleanups.append(lambda: s.party(True))
    s.cleanups.append(lambda: s.call("snowfeel", "cover", "auto"))
    s.check("s104 is a stage where it snows on you (LP1 0x00693FE0)", st.get("stage_rule") == 1, rule=st.get("stage_rule"))
    c0 = st.get("counter", -1)
    s.sleep(4.0)
    st = status(s)
    c1 = st.get("counter", -1)
    s.number("counter_rise_per_s", round((c1 - c0) / 4.0, 2))
    s.check("snow counter rises in the falling snow (LP1 ~2.7 / s)", c0 >= 0 and (c1 > c0 or c1 == 255), before=c0, after=c1)
    wayne = st.get("wayne", [])
    s.check("Wayne's parts carry the snow layer (4 parts, >= 1 layer material)",
            any("parts 4" in w and "layer materials 0" not in w for w in wayne), wayne=wayne,
            want="lp1_char.py build (LP1CHAR_SNOW default on)")

    # the layer shows: free camera on Wayne, time paused, counter 0 vs 255
    s.ok("dev", "pose", "front", "2.2"); s.cleanups.append(lambda: s.call("dev", "pose", "off"))
    s.pause(); s.cleanups.append(s.resume); s.sleep(1.0)
    s.call("snowfeel", "cover", 0); s.sleep(0.5); a = s.shot(); s.sleep(1.1)   # shot names are per second (Lumen8)
    s.call("snowfeel", "cover", 255); s.sleep(0.5); b = s.shot(); s.sleep(0.4)
    A, B = I.small(a), I.small(b)
    w, h = 320, 180   # Wayne stands in the middle third
    mid = [k for k in range(len(A)) if w // 3 <= k % w < 2 * w // 3]
    changed = 100.0 * sum(1 for k in mid if abs(I.luma(A[k]) - I.luma(B[k])) > 10) / len(mid)
    lift = sum(I.luma(B[k]) - I.luma(A[k]) for k in mid) / len(mid)
    s.number("layer_changed_pct", round(changed, 2)); s.number("layer_luma_lift", round(lift, 2))
    s.check("snow layer visible on Wayne at 255 (whiter than at 0)", changed > 0.5 and lift > 0.2, changed=changed, lift=lift)
    s.call("snowfeel", "cover", "auto")
    s.resume(); s.call("dev", "pose", "off"); s.sleep(0.5)

    # kicked-up snow: walk, jump, roll
    st0 = status(s)
    s.write("dev.keys", 1); s.cleanups.append(lambda: s.write("dev.keys", 0))
    s.sleep(2.0)
    s.write("dev.keys2", 2); s.sleep(0.2); s.write("dev.keys2", 0); s.sleep(1.6)
    s.write("dev.keys", 17); s.sleep(0.3); s.write("dev.keys", 1); s.sleep(1.5)
    s.write("dev.keys", 0); s.sleep(0.5)
    st1 = status(s)
    d = {k: st1.get(k, 0) - st0.get(k, 0) for k in ("steps", "step_effects", "jumps", "landings", "rolls", "spawn_failed")}
    for k, v in d.items():
        s.number(k, v)
    s.check("foot contacts chained (your class's vtable)", st1.get("vtables", 0) >= 1, vtables=st1.get("vtables"))
    s.check("steps put LP1 snow puffs down", d["steps"] > 2 and d["step_effects"] >= d["steps"], **d)
    s.check("jump take-off and landing seen", d["jumps"] >= 1 and d["landings"] >= 1, **d)
    s.check("roll seen", d["rolls"] >= 1, **d)
    s.check("no effect failed to spawn (lp1_effects.py --stage s104: lpc\\fx\\unit\\*_snow.efl)", d["spawn_failed"] == 0, **d)

    # SnowFeel2 2026-11-28: other floors (LP1 floor material -> materialVariant: the warehouse concrete is LP1 material 2
    # -> foot_v2) and footprints on ordinary snow (LP1 material 0: the mound at -18000 -4500)
    for name, pos, key in (("concrete", (-10500, -18250, 0), "other_floor_steps"), ("ordinary snow", (-18000, -16300, -4500), "prints")):
        a = status(s)
        s.teleport(*pos, settle=2.0)
        s.write("dev.keys", 1); s.sleep(1.6); s.write("dev.keys", 0); s.sleep(0.4)
        b = status(s)
        n = b.get(key, 0) - (a.get(key, 0) if b.get("steps", 0) >= a.get("steps", 0) else 0)
        s.number(key, n)
        s.check("%s: %s" % (name, "LP1's floor-variant puffs (foot_v2)" if key == "other_floor_steps" else "LP1 footprints (print_l / _r)"),
                n > 0 and b.get("spawn_failed", 0) == a.get("spawn_failed", 0), n=n, floors=b.get("step_floor_materials"),
                failed=b.get("spawn_failed"), floor_file=b.get("floor_file"))
