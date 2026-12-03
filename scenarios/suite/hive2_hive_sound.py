"""Hive2 2026-11-24 (parity s111-AU03, WP-I): s111's LP1 SE zones (lp1-port/lp1_hivesound.py through lp1_sound.py): the
waterfall emitters EF_TAKI (LP1 SE file 2, 9 zones, CHECK bit 1 = always-on positional emitters) play from the load,
the hive hall's insects EF_HAMUSHI1 (file 83) start when you enter its zone; reverb zones + LP1's reverb presets load
(rv.seg / reverb.lprev). Checked by the SE voices' packages (sSound +0x20, 128 x 0x4E0, +0x4D0 the rSoundPackage):
our copies are muted in the background, nothing is listened to."""
import struct

NAME = "s111: LP1 positional SE zones (EF_TAKI, EF_HAMUSHI1) play"
TAGS = ("lp1", "audio", "s111", "hivesound")
XFAIL = None


def voices(s):
    snd = s.read("@%d:u32" % 0x018DE7F8)
    out = []
    for i in range(128):
        v = snd + 0x20 + 0x4E0 * i
        if s.read("@%d:u32" % (v + 0x10)) != 1:
            continue
        pkg = s.read("@%d:u32" % (v + 0x4D0))
        if not pkg:
            continue
        b = b""
        for k in range(16):
            w = s.read("@%d:u32" % (pkg + 4 + 4 * k))
            if not isinstance(w, int):
                break
            b += struct.pack("<I", w & 0xFFFFFFFF)
            if b"\0" in b:
                break
        out.append(b.split(b"\0")[0].decode("latin1", "replace"))
    return out


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.call("freecam", "off")        # the listener is the camera
    s.warp("lp1 104")
    s.warp("lp1 111")
    s.sleep(2.0)
    v = voices(s)
    taki = sum(1 for p in v if p.lower().endswith("ef_taki"))
    s.number("ef_taki_voices", taki)
    s.check("waterfall emitters EF_TAKI playing (LP1 CHECK bit 1 zones)", taki >= 1, voices=v)
    # Bisect 2026-12-03: EF_HAMUSHI1 is a one-shot per entry since Sound10 (2026-11-29, LP1's rule; it used to loop for
    # ever): its voice starts at the entry and is over ~2.7 s later, so one look 3 s after the teleport missed it (failed
    # on main). Judged by the door's SE events since the teleport (cue_se request / cue_sev voice start), voices as detail.
    seq = s.event_seq()
    s.teleport(-2390, 1250, -26580, settle=0.0)
    v = voices(s)
    s.sleep(3.0)
    ev = [e for e in s.events(seq) if e.get("kind") in ("cue_se", "cue_sev")
          and str(e.get("path", "")).lower().endswith("ef_hamushi1")]
    started = any(e.get("kind") == "cue_sev" for e in ev) or any(p.lower().endswith("ef_hamushi1") for p in v)
    s.number("ef_hamushi1_events", len(ev))
    s.check("hall insects EF_HAMUSHI1 start in their zone", started, events=ev[:4], voices=v)
