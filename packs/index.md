# System packs (LP2 game functions by system)

Chris 2026-11-06: group all the functions in sections and pass them to whoever works on what. A teammate gets its pack instead of hunting through Ghidra. Regenerate: `python work\packs\packs.py` (after names change).
Decompiles for a pack: `work\packs\pack.ps1 -System <slug> -For <teammate>` (main project, read-only, into scratch).

Coverage: **36286 of 41001** game functions (89%) have a system, 636 are shared utility code, 4079 have none yet (before: 20176 by class namespace, 22041 with function_map.csv's subsystem column).

| pack | system | functions | high | medium | low | named | DLL touches | engine note |
|---|---|---|---|---|---|---|---|---|
| [camera](camera.md) | Camera | 339 | 304 | 26 | 9 | 334 | 32 | camera.md |
| [input](input.md) | Input | 245 | 215 | 14 | 16 | 229 | 11 | input.md |
| [hud](hud.md) | HUD | 450 | 425 | 16 | 9 | 439 | 14 | hud-flash.md |
| [ui](ui.md) | UI/Flash (menus) | 2837 | 2483 | 73 | 281 | 2693 | 58 | hud-flash.md |
| [effects](effects.md) | Effects | 1219 | 1134 | 54 | 31 | 1158 | 19 | effects.md |
| [collision](collision.md) | Collision/Havok glue | 1654 | 1471 | 58 | 125 | 1552 | 45 | collision.md, physics-havok.md |
| [motion](motion.md) | Motion/Animation | 488 | 371 | 83 | 34 | 477 | 5 | units-and-characters.md, ../motion.md |
| [vs](vs.md) | Vital Suits | 4034 | 3883 | 45 | 106 | 3648 | 36 | vital-suits.md |
| [player-move](player-move.md) | Player movement | 438 | 412 | 19 | 7 | 381 | 26 | units-and-characters.md, ../sprint.md |
| [player](player.md) | Player | 641 | 565 | 2 | 74 | 562 | 41 | units-and-characters.md |
| [weapons](weapons.md) | Weapons | 3511 | 3254 | 141 | 116 | 3322 | 59 | weapons.md |
| [enemy](enemy.md) | Enemy | 5297 | 4851 | 15 | 431 | 4764 | 80 | units-and-characters.md |
| [objects](objects.md) | Stage objects (uOm) | 4486 | 4425 | 13 | 48 | 4413 | 43 | units-and-characters.md |
| [ai](ai.md) | AI | 2184 | 2022 | 19 | 143 | 2029 | 67 | ai-and-think.md |
| [mission](mission.md) | Mission FSM | 785 | 727 | 13 | 45 | 728 | 3 | game-state.md |
| [area](area.md) | Area loading | 1855 | 1681 | 71 | 103 | 1788 | 120 | areas-and-loading.md |
| [rendering](rendering.md) | Rendering | 1655 | 1485 | 70 | 100 | 1574 | 37 | rendering.md |
| [sound](sound.md) | Sound | 1027 | 906 | 45 | 76 | 948 | 47 | sound.md |
| [network](network.md) | Network | 1997 | 1066 | 502 | 429 | 1816 | 11 | network.md |
| [save](save.md) | Save | 134 | 69 | 23 | 42 | 118 | 5 | save.md |
| [core](core.md) | MT core/Resources | 1010 | 897 | 4 | 109 | 942 | 33 | mt-core.md, resources.md |
| [lp1-glue](lp1-glue.md) | LP1 port glue | 502 | 379 | 31 | 27 | 493 | 502 | lp1.md |
| [shared](shared.md) | Shared utility code | 636 | 0 | 0 | 0 | 503 | 54 |  |
| [none](none.md) | No system yet | 4079 | 0 | 0 | 0 | 2347 | 35 |  |

Confidence: high = the function's class (namespace / vtable) is in the system; medium = its name, a singleton it uses or its strings say so, or 2+ callers all in the system; low = one caller, callee-only or majority guesses.
Method and rules: `classify.py` (CLASS_RULES / NAME_RULES / STRING_RULES). `systems.csv` = one row per function.
