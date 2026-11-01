# LP1 enemies: first in-game test (2026-10-31)

Tables: `redirect_env_full_<stage>.txt` for s104, s111, s102, rebuilt with Permafrost's recipe (1-08's ObjSets out) plus Thermal's `objset_manifest.json` (ObjSet_lp1 as mType 12, AreaSet_lp1 for 14, lp1_units for 39), then `env_mod.py`.

## Symptom

Chris: "no collision", then a black screen. The player and partners hang under the visible ground in the falling pose and don't move for minutes. If you move around in that state, the position eventually turns into NaN; the camera follows it and the world goes black (only the HUD is drawn). The log shows `dev: fly on at (-nan, -nan, -nan)`.

## Bisect (s104, hands-off quick start, `work\scratch\nanwatch.ps1`, screenshots in `work\scratch\shots\nw_s104_*.png`)

| ObjSet_lp1 content | Result |
|---|---|
| none (Permafrost's recipe only) | stands |
| Thermal's full set, with or without the AreaSet swap | hangs |
| full set, no units archive swap | hangs |
| Om only / Vs only / Ak only | stands |
| Wp only | hangs |
| uWp01 + uWp04 | stands |
| uWp08 (kind 4) | stands |
| **uWp05 (kind 0)** | **hangs** |

There are no missing-file log lines. The area most likely waits forever for uWp05's resources, so collision is never switched on.

## Interim fix

uWp05 is removed from `ObjSet_lp1.osf` in s104 (5 records), s111 (1) and s102 (6). The originals are kept as `ObjSet_lp1.thermal.osf`, and the tables are rebuilt. s104 now loads normally: LP1 ObjSet, AreaSet and units archive all `ok`, all four players on the ground, LP1 VS at the start. The real fix (why uWp05 hangs; fix or remap it for all 37 stages; check other classes for the same problem) is with Thermal.

## Chris's s104 play session (22:35–23:00)

Works: Akrid fights (Akrid bursting out of the cliff), three partners fighting and collecting thermal energy, LP1 VS, fences with shadows, buildings, snow slopes.

Open, all routed:
| Issue | Owner | Lead |
|---|---|---|
| Data post spawns as a small canister and can't be activated | Thermal | LP1 `kind` kept as-is; LP2's kind for uOm7100 likely means a different variant. Check kind and userData for every shared class |
| Snow mound shows "Q Dig" but digging does nothing | Thermal | Same kind/userData question, or the area script (`AreaScript=2` test) |
| See-through ice wall, plus a black untextured surface, at x -7343 y -17761 z 2402 | Whiteout | Culling (LP1 two-sided) or alpha mode; lightmaps |
| Canyons much too dark; snow mounds dark blue-grey | Whiteout | The black area cube may darken objects too; tonight's light picks |
| Floating dark block in the sky; rocks hanging over a slope (maybe debris in flight) | Thermal | Objects that LP1's mission script sets falling or attaches |
| Partners get stranded far away | me | Partner catch-up teleport (`[Coop] PartnerCatchUp`) after finding character positions (the overlay's player table reads per-player records, not characters) |
| Radar empty | later | Radar image for LP1 maps |

## Also this session

- **FOV hook bug** (independent of the above): aiming compounded our FOV scale every frame until it overflowed to infinity and then NaN. Fixed in `camera.cpp` (commit 248f954).
- **Area script skip** (`[LP1Test] AreaScript=1`): no auto-end after 5+ min in Chris's s102 run.
