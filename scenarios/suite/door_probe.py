"""The door's own probe features: field-path reads, unit refs, events, stale refs (Probe 2026-11-06)."""
NAME = "door probe: field paths, unit refs, events"
NEEDS = "dev"
TAGS = ("door", "quick")


def run(s):
    st = s.ok("probe", "status")
    s.check("LPC.types loaded", st.get("types") == "loaded", classes=st.get("classes"), fields=st.get("fields"))
    s.number("scan_ms", st.get("scan_ms", -1), " ms")
    life = s.read("player.mLife")
    s.check("player.mLife decodes", 0 < life <= 100000, life=life)
    pos = s.pos()
    y = s.read("player.mPos.y")
    s.check("player.mPos.y = read player pos", abs(y - pos[1]) < 50, path=y, composite=pos[1])
    fov = s.read("@g_sCamera.mViewport[0].mpCamera->mFov")
    s.check("pointer path to the camera FOV", 1 < fov < 180, fov=fov)
    s.party(False)
    seq = s.event_seq()
    s.ok("spawn", "uAk09", "here")
    ev = s.wait_event("unit_spawned", since=seq, timeout=5, **{"class": "uAk09"})
    s.check("unit_spawned event", ev.get("ok"), event=ev.get("event", {}).get("ref"))
    if not ev.get("ok"):
        return
    ref = ev["event"]["ref"]
    s.check("unit ref reads", s.read("unit:%s.mLife" % ref) > 0, ref=ref)
    s.write("unit:%s.mLife" % ref, 0, unsafe=True, undo=False)
    k = s.wait_event("unit_killed", since=seq, timeout=5, ref=ref)
    s.check("unit_killed event", k.get("ok"), ref=ref)
    s.ok("dev", "clear")
    gone = s.wait_event("unit_removed", since=seq, timeout=15, ref=ref)
    s.check("unit_removed event", gone.get("ok"), ref=ref)
    r = s.call("read", "unit:%s.mPos" % ref)
    s.check("stale ref answers an error", not r.get("ok") and "stale" in r.get("error", ""), error=r.get("error"))
    s.party(True)
