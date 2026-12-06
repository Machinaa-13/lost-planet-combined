"""Map223 2026-12-02 (s223 review pairs r21 / r23 / r24 / cp1, work\\scratch\\map223\\review\\pairs): LP1 draws its data
posts plain; ours drew LP2's goal outline (a white silhouette, near or far) around every uOm7100. LP2 gives every
uOm71xx outline style 3 at its spawn (uCharacter::vfunc_05 0x009B3690 -> FUN_009B35F0: mOutlineFilterUniqueId 193);
lp1_datapost.cpp puts it back to -1 (= none, the uCharacter ctor's value) on LP1 stages.
  1. warp lp1 223: every uOm7100 present has mOutlineFilterUniqueId -1 (LP1: no outline).
  2. [Feel] ObjectiveMarkers 1 (the Modern feel toggle) and a fresh load: LP2's outline (193) is back."""
NAME = "s223 data posts: no LP2 goal outline on LP1 stages (mOutlineFilterUniqueId -1)"
NEEDS = None
TAGS = ("lp1", "s223", "datapost", "map223")
XFAIL = None


def skip_demos(s):
    for _ in range(40):
        d = s.call("mission", "demo")
        if d.get("state") == "playing":
            s.call("mission", "demo", "skip")
        elif d.get("state") in (None, "idle"):
            break
        s.sleep(0.5)


def post_ids(s):
    posts = s.units("--kind", "O", "--class", "uOm7100", "--limit", "0", "--fields", "mOutlineFilterUniqueId")
    return [(u.get("fields") or {}).get("mOutlineFilterUniqueId") for u in posts]


def run(s):
    s.ini("Feel.ObjectiveMarkers", "0")
    s.warp("lp1 223", fresh=True)
    skip_demos(s)
    s.sleep(2.0)
    ids = post_ids(s)
    s.check("1. s223: data posts present", len(ids) >= 1, posts=len(ids))
    s.check("1. s223: no post carries LP2's goal outline (id -1; LP2 gives 193)", ids and all(i == -1 for i in ids), ids=ids)

    s.ini("Feel.ObjectiveMarkers", "1")
    s.warp("lp1 223", fresh=True)
    skip_demos(s)
    s.sleep(2.0)
    ids = post_ids(s)
    s.check("2. [Feel] ObjectiveMarkers 1: LP2's outline back (193)", ids and all(i == 193 for i in ids), ids=ids)
