"""SnowCover2 2026-11-28: on LP1 stages target marks are drawn solid (lp1_pickuplook.cpp) while ground weapons keep LP2's
pickup look (Chris 2026-11-28: "I would keep pickups like LP2"; [LP1Test] PickupSolid=0 default), and LP1's
wrecks sit where LP1's Havok settles them (lp1_osf.py CAR_SETTLE). LP2 fades a pickup with the camera's distance
(uCharacter +0x1188 mFinalTransparency: 0.66 at 2.9 m on s104's p01 MG, an outline only at 1.3 m); LP1 draws it solid.
Checks, s104: the p01 uWp30 at (-3945, -17481, 11198) with the free camera 2.9 m away still fades (mTransparency
+0x1A0 < 1: LP2's look); the mark at (-7318, -17584, 10262) with the camera 1.5 m away stays solid (1); lp1.pickupSolid counts; the k3 saloon stands at LP1's
settled height -17325 (record -17367.5, LP1o measured -17325) less the drift drop (-17358) and the garage saloon at (-13423, -18315, -410) at -18335."""
NAME = "s104 marks solid / pickups LP2 look near the camera, wrecks settled as LP1"
NEEDS = None
TAGS = ("lp1", "s104", "snowcover")
XFAIL = None

P01 = (-3945.3, -17481.1, 11198.4)


def nearest(us, cls, pos):
    c = [u for u in us if u["class"] == cls]
    return min(c, key=lambda u: sum((a - b) ** 2 for a, b in zip(u["pos"], pos)), default=None)


def run(s):
    s.call("cheat", "god", "on")
    s.cleanups.append(lambda: s.call("cheat", "god", "off"))
    s.cleanups.append(lambda: s.call("freecam", "off"))
    s.cleanups.append(lambda: s.call("fly", "off"))
    s.warp("lp1 104")
    s.sleep(2.0)
    s.ok("fly", "on")
    s.ok("teleport", -3945, -17467, 11648)
    s.sleep(1.5)
    us = s.units("list", "--kind", "W", "--limit", "0", "--raw")
    w = nearest(us, "uWp30", P01)
    if not w or abs(w["pos"][0] - P01[0]) > 60 or abs(w["pos"][2] - P01[2]) > 60:
        s.check("the p01 MG pickup is there", False, nearest=w and w["pos"])
        return
    a = int(w["addr"], 16)
    s.ok("freecam", "on")
    s.ok("freecam", "pose", -3945, -17377, 11458, -3945, -17507, 11198, 50)
    s.sleep(1.0)
    t = float(s.read("@0x%X:f32" % (a + 0x1A0), 0))
    s.check("ground MG keeps LP2's camera fade 2.9 m away (mTransparency < 1, Chris's call)", t < 0.99, transparency=t)
    ms = s.units("list", "--class", "uOm7003", "--limit", "0", "--raw")
    m = nearest(ms, "uOm7003", (-7318.2, -17584.0, 10261.6))
    if not m:
        s.check("the s104 target mark is there", False)
    else:
        s.ok("teleport", -7318, -17500, 10700)
        s.sleep(1.5)
        s.ok("freecam", "pose", -7318, -17520, 10400, -7318, -17560, 10262, 50)
        s.sleep(1.0)
        t = float(s.read("@0x%X:f32" % (int(m["addr"], 16) + 0x1A0), 0))
        s.check("target mark drawn solid 1.5 m away (mTransparency 1, as LP1)", t >= 0.999, transparency=t)
    s.check("solid draws counted (marks)", float(s.read("lp1.pickupSolid", 0)) > 0, n=s.read("lp1.pickupSolid", 0))
    os_ = s.units("list", "--class", "uOm86*", "--limit", "0", "--raw")
    k3 = nearest(os_, "uOm8613", (-1489.1, -17367.5, 9014.6))
    # LP1 settles it to -17325; ours then lowers it with the drawn drift (lp1_deepsnow.object_sink, 33 cm there)
    s.check("k3 saloon at LP1's settled height less the drift drop (-17358)", k3 and abs(k3["pos"][1] - -17358) < 10,
            y=k3 and k3["pos"][1])
    g = nearest(os_, "uOm8613", (-13423.0, -18315.3, -409.5))
    s.check("garage saloon down on the floor (-18335) as in LP1", g and abs(g["pos"][1] - -18335.3) < 3, y=g and g["pos"][1])
