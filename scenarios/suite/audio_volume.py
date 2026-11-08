"""Volume 2026-11-07 (Chris: "can you add audio volume in the settings"): the AUDIO page's volume rows reach LP2's mixer
live. [Audio] MusicVolume / EffectsVolume / VoiceVolume / MenuMusicVolume written through the door (as the rows do)
-> sSound's category masters (+0x3CF0C SE, +0x3CF10 BGM, +0x3CF14 Env, +0x3CF18 Voice, +0x3CF1C System, +0x3CF20
Event) = LP2's scene scale (sPlanet2Sound +0x42AEC..) x the setting within a second; an LP1 radio line (voice bank)
plays at VOICE, not EFFECTS; an LP1 cut-scene soundtrack (lpc\\demo\\ stream) at VOICE, not MUSIC (ui_volume.cpp's
per-voice gain). The copy stays silent: MasterVolume 0 for the run, and the total LP2 applies is checked to be 0.
Reads ui_volume.cpp's stats struct (address in LPC.log "audio: volumes ... stats at 0x...")."""
import os
import re
import struct

NAME = "audio: volume rows reach LP2's mixer live (music, effects, voice, LP1 radio, LP1 cut-scene)"
NEEDS = "lp1 104"
TAGS = ("audio", "ui")
XFAIL = None

SOUND = 0x018DE7F8
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


def f32(u):
    return struct.unpack("<f", struct.pack("<I", int(u) & 0xFFFFFFFF))[0]


def stats_addr(copy):
    log = open(os.path.join(ROOT, "game", copy, "LPC.log"), "rb").read().decode("latin1")
    m = re.findall(r"audio: volumes .*stats at 0x([0-9A-Fa-f]+)", log)
    return int(m[-1], 16) if m else None


def stats(s, a):
    raw = [s.read("@0x%X:u32" % (a + 4 * k)) for k in range(28)]
    return {"magic": raw[0], "vol": raw[1:6], "masters": [f32(x) for x in raw[6:12]], "total": f32(raw[12]),
            "voiceSe": f32(raw[13]), "demoBgm": f32(raw[14]), "apply": raw[15], "gain": raw[17:20],
            "lastM": [f32(x) for x in raw[20:23]], "menu": raw[23], "mute": raw[24], "bgMuted": raw[25]}


def mixer(s):
    snd = s.read("@0x%X:u32" % SOUND)
    m = [s.read("@0x%X:f32" % (snd + 0x3CF08 + 4 * i)) for i in range(7)]       # total SE BGM Env Voice System Event
    base = [s.read("@0x%X:f32" % (snd + 0x42AEC + 4 * i)) for i in range(6)]    # SE BGM Env Event System Voice
    return m, base, s.read("@0x%X:u8" % (snd + 0x42B04))


def near(a, b):
    return abs(a - b) < 0.011


def run(s):
    a = stats_addr(s.copy)
    s.check("stats address in LPC.log", a is not None)
    if a is None:
        return
    s.ini("Audio.MasterVolume", 0)          # silent for Chris, whatever the copy had
    s.sleep(0.8)
    st = stats(s, a)
    s.check("ui_volume hooks in", st["magic"] == 0x534C4F56, magic="%08X" % st["magic"])
    a0 = st["apply"]
    s.sleep(1.0)
    st = stats(s, a)
    s.number("apply_per_s", st["apply"] - a0)
    s.check("LP2's apply runs every sound update (ours)", st["apply"] - a0 > 20, calls=st["apply"] - a0)
    m, base, mute = mixer(s)
    s.check("silent: LP2's total is 0", m[0] == 0.0, total=m[0], bgMuted=st["bgMuted"])

    # live: the rows' keys -> category masters
    s.ini("Audio.MusicVolume", 40)
    s.ini("Audio.EffectsVolume", 60)
    s.ini("Audio.VoiceVolume", 20)
    s.ini("Audio.MenuMusicVolume", 80)
    s.sleep(1.0)
    st = stats(s, a)
    m, base, mute = mixer(s)
    s.check("settings read live", st["vol"][1:5] == [40, 60, 20, 80], vol=st["vol"])
    bgm = (0.8 if st["menu"] else 0.4) * base[1]
    want = [0 if mute else base[0] * 0.6, bgm, 0 if mute else base[2] * 0.6, base[5] * 0.2, base[4] * 0.2, base[3] * 0.2]
    got = m[1:7]
    s.check("category masters = scene scale x setting", all(near(g, w) for g, w in zip(got, want)),
            got=["%.3f" % x for x in got], want=["%.3f" % x for x in want], mute=mute, menu=st["menu"])

    # LP1 radio line (lpc\voice\RV_0100): VOICE, not EFFECTS
    g0 = st["gain"][1]
    s.ok("mission", "audio", "voice", 2, 42)
    s.sleep(1.5)
    st = stats(s, a)
    s.number("voice_bank_gain_calls", st["gain"][1] - g0)
    s.check("LP1 radio plays at VOICE", st["gain"][1] > g0 and near(st["lastM"][1], st["voiceSe"]) and
            near(st["voiceSe"], 0 if st["mute"] else base[0] * 0.2),
            calls=st["gain"][1] - g0, used="%.3f" % st["lastM"][1], voice="%.3f" % st["voiceSe"], effects="%.3f" % m[1])
    s.call("mission", "audio", "stop")

    # LP1 cut-scene soundtrack (BGM stream from lpc\demo\): VOICE, not MUSIC
    g0 = st["gain"][2]
    r = s.call("mission", "demo", "play", "d22x01")
    if r.get("ok"):
        s.cleanups.append(lambda: s.call("mission", "demo", "skip"))
        s.sleep(6.0)
        st = stats(s, a)
        s.number("demo_gain_calls", st["gain"][2] - g0)
        s.check("LP1 cut-scene soundtrack plays at VOICE", st["gain"][2] > g0 and near(st["lastM"][2], st["demoBgm"]) and
                near(st["demoBgm"], base[1] * 0.2), calls=st["gain"][2] - g0, used="%.3f" % st["lastM"][2],
                music="%.3f" % m[2])
        s.call("mission", "demo", "skip")
        s.sleep(2.0)
    else:
        s.check("LP1 cut-scene d22x01 starts", False, error=r.get("error"))
