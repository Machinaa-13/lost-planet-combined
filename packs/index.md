# System packs (LP2 game functions by system)

Chris 2026-11-06: group all the functions in sections and pass them to whoever works on what. A teammate gets its pack instead of hunting through Ghidra. Regenerate: `python work\packs\packs.py` (after names change).
Decompiles for a pack: `work\packs\pack.ps1 -System <slug> -For <teammate>` (main project, read-only, into scratch).

Coverage: **37993 of 42984** game functions (88%) have a system, 562 are shared utility code, 4429 have none yet (before: 22064 by class namespace, 22040 with function_map.csv's subsystem column).

| pack | system | functions | high | medium | low | named | DLL touches | engine note |
|---|---|---|---|---|---|---|---|---|
| [camera](camera.md) | Camera | 371 | 335 | 30 | 6 | 371 | 32 | camera.md |
| [input](input.md) | Input | 280 | 257 | 12 | 11 | 278 | 11 | input.md |
| [hud](hud.md) | HUD | 459 | 435 | 16 | 8 | 459 | 14 | hud-flash.md |
| [ui](ui.md) | UI/Flash (menus) | 2941 | 2669 | 44 | 228 | 2936 | 58 | hud-flash.md |
| [effects](effects.md) | Effects | 1609 | 1539 | 52 | 18 | 1609 | 19 | effects.md |
| [collision](collision.md) | Collision/Havok glue | 1882 | 1718 | 57 | 107 | 1875 | 46 | collision.md, physics-havok.md |
| [motion](motion.md) | Motion/Animation | 551 | 416 | 107 | 28 | 550 | 5 | units-and-characters.md, ../motion.md |
| [vs](vs.md) | Vital Suits | 4080 | 4011 | 31 | 38 | 4076 | 36 | vital-suits.md |
| [player-move](player-move.md) | Player movement | 443 | 415 | 25 | 3 | 443 | 26 | units-and-characters.md, ../sprint.md |
| [player](player.md) | Player | 633 | 586 | 2 | 45 | 633 | 41 | units-and-characters.md |
| [weapons](weapons.md) | Weapons | 3552 | 3316 | 161 | 75 | 3552 | 59 | weapons.md |
| [enemy](enemy.md) | Enemy | 5348 | 5256 | 9 | 83 | 5345 | 80 | units-and-characters.md |
| [objects](objects.md) | Stage objects (uOm) | 4497 | 4450 | 8 | 39 | 4497 | 43 | units-and-characters.md |
| [ai](ai.md) | AI | 2272 | 2161 | 17 | 94 | 2271 | 67 | ai-and-think.md |
| [mission](mission.md) | Mission FSM | 844 | 809 | 10 | 25 | 844 | 3 | game-state.md |
| [area](area.md) | Area loading | 1891 | 1728 | 86 | 77 | 1891 | 120 | areas-and-loading.md |
| [rendering](rendering.md) | Rendering | 1892 | 1728 | 94 | 70 | 1872 | 38 | rendering.md |
| [sound](sound.md) | Sound | 1179 | 1070 | 46 | 63 | 1155 | 47 | sound.md |
| [network](network.md) | Network | 2026 | 1112 | 512 | 402 | 1975 | 11 | network.md |
| [save](save.md) | Save | 143 | 82 | 23 | 38 | 141 | 5 | save.md |
| [core](core.md) | MT core/Resources | 1100 | 1003 | 3 | 94 | 1098 | 34 | mt-core.md, resources.md |
| [lp1-glue](lp1-glue.md) | LP1 port glue | 507 | 381 | 31 | 28 | 507 | 507 | lp1.md |
| [shared](shared.md) | Shared utility code | 562 | 0 | 0 | 0 | 559 | 54 |  |
| [none](none.md) | No system yet | 4429 | 0 | 0 | 0 | 3165 | 38 |  |

Confidence: high = the function's class (namespace / vtable) is in the system; medium = its name, a singleton it uses or its strings say so, or 2+ callers all in the system; low = one caller, callee-only or majority guesses.
Method and rules: `classify.py` (CLASS_RULES / NAME_RULES / STRING_RULES). `systems.csv` = one row per function.
