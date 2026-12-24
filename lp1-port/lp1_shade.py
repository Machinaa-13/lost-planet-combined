"""LP1's baked per-vertex shade: the 4th byte of the tangent (Paint1 / Paint2 2026-12-22).
LP1's XfMaterialStandard multiplies specular, reflection and the per-pixel lights by it (v1.w), never the SH light;
LP2's unit pixel shaders multiply the SH light too, so a unit that is mostly SH-lit gets darker than LP1's. 255 = no
shade. Our converters wrote 255 everywhere before.
Only vertices with 1..4 weights have it: the 8-weight ones (cut-scene faces hm90 / 91 / 92 / 94, material word 1 low bits
4) keep their 8th weight in that byte and have no tangent (0 on nearly all: read as a shade it would black the faces out).

On by default only where it was measured to come closer to LP1 (ON). Tried and NOT closer, so off (dark numbers = luma,
LP1 / without / with): Gale's face s223 139 / 105 / 97, his jacket 234 / 201 / 188, Sepia shell s111 145 / 92 / 64, Wayne's
coat in d11x00 90 / 43 / 33. Wayne's helmet and vest in play do get closer (s223 28 / 50 / 42, 25 / 47 / 41); his lit coat
isn't measured. Nests, the Green Eye, ak00, the squad and the canister: not measured against LP1.

  --vertex-shade lp1 | all | none   on the command line of any converter that imports this (or LPC_VERTEX_SHADE);
                                    all = every family (tests), none = the files of before, byte for byte
"""
import os, sys

ON = {"vs", "ak09"}          # families: vs, people, cutscene, prop, or an Akrid's model name


def _switch():
    v = os.environ.get("LPC_VERTEX_SHADE", "")
    if "--vertex-shade" in sys.argv:           # taken out here: some converters read sys.argv by hand
        i = sys.argv.index("--vertex-shade")
        if i + 1 >= len(sys.argv):
            sys.exit("--vertex-shade needs lp1, all or none")
        v = sys.argv[i + 1]
        del sys.argv[i:i + 2]
    if v not in ("", "lp1", "all", "none"):
        sys.exit("--vertex-shade: lp1, all or none, not %r" % v)
    return v or "lp1"


MODE = _switch()


def on(family):
    return MODE == "all" or (MODE == "lp1" and family in ON)


def of(v, family):
    """the shade byte to write for a vertex dict of Lp1Skin.vertex / Lp1ObjSkin.vertex"""
    return v.get("shade", 255) if on(family) else 255
