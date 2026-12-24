# System packs (LP2 game functions by system)

Chris 2026-11-06: group all the functions in sections and pass them to whoever works on what. A teammate gets its pack instead of hunting through Ghidra. Regenerate: `python work\packs\packs.py` (after names change).
Decompiles for a pack: `work\packs\pack.ps1 -System <slug> -For <teammate>` (main project, read-only, into scratch).

Coverage: **36230 of 41001** game functions (88%) have a system, 648 are shared utility code, 4123 have none yet (before: 20015 by class namespace, 22041 with function_map.csv's subsystem column).

| pack | system | functions | high | medium | low | named | DLL touches | engine note |
|---|---|---|---|---|---|---|---|---|
| [camera](camera.md) | Camera | 339 | 304 | 26 | 9 | 330 | 31 | camera.md |
| [input](input.md) | Input | 245 | 215 | 14 | 16 | 226 | 11 | input.md |
| [hud](hud.md) | HUD | 450 | 425 | 16 | 9 | 433 | 14 | hud-flash.md |
| [ui](ui.md) | UI/Flash (menus) | 2837 | 2482 | 74 | 281 | 2628 | 57 | hud-flash.md |
| [effects](effects.md) | Effects | 1214 | 1123 | 59 | 32 | 1129 | 19 | effects.md |
| [collision](collision.md) | Collision/Havok glue | 1621 | 1460 | 55 | 106 | 1487 | 42 | collision.md, physics-havok.md |
| [motion](motion.md) | Motion/Animation | 480 | 371 | 78 | 31 | 458 | 5 | units-and-characters.md, ../motion.md |
| [vs](vs.md) | Vital Suits | 4085 | 3861 | 59 | 165 | 3378 | 32 | vital-suits.md |
| [player-move](player-move.md) | Player movement | 437 | 411 | 19 | 7 | 376 | 25 | units-and-characters.md, ../sprint.md |
| [player](player.md) | Player | 643 | 563 | 2 | 78 | 549 | 41 | units-and-characters.md |
| [weapons](weapons.md) | Weapons | 3458 | 3179 | 150 | 129 | 3137 | 58 | weapons.md |
| [enemy](enemy.md) | Enemy | 5326 | 4801 | 19 | 506 | 4627 | 77 | units-and-characters.md |
| [objects](objects.md) | Stage objects (uOm) | 4424 | 4352 | 17 | 55 | 4297 | 42 | units-and-characters.md |
| [ai](ai.md) | AI | 2185 | 2021 | 19 | 145 | 1976 | 62 | ai-and-think.md |
| [mission](mission.md) | Mission FSM | 786 | 725 | 13 | 48 | 712 | 3 | game-state.md |
| [area](area.md) | Area loading | 1875 | 1679 | 70 | 126 | 1584 | 120 | areas-and-loading.md |
| [rendering](rendering.md) | Rendering | 1659 | 1483 | 70 | 106 | 1552 | 37 | rendering.md |
| [sound](sound.md) | Sound | 1026 | 903 | 47 | 76 | 921 | 47 | sound.md |
| [network](network.md) | Network | 1997 | 1066 | 502 | 429 | 1800 | 9 | network.md |
| [save](save.md) | Save | 134 | 69 | 22 | 43 | 115 | 5 | save.md |
| [core](core.md) | MT core/Resources | 1009 | 894 | 4 | 111 | 923 | 29 | mt-core.md, resources.md |
| [lp1-glue](lp1-glue.md) | LP1 port glue | 485 | 366 | 31 | 25 | 469 | 485 | lp1.md |
| [shared](shared.md) | Shared utility code | 648 | 0 | 0 | 0 | 499 | 53 |  |
| [none](none.md) | No system yet | 4123 | 0 | 0 | 0 | 2178 | 35 |  |

Confidence: high = the function's class (namespace / vtable) is in the system; medium = its name, a singleton it uses or its strings say so, or 2+ callers all in the system; low = one caller, callee-only or majority guesses.
Method and rules: `classify.py` (CLASS_RULES / NAME_RULES / STRING_RULES). `systems.csv` = one row per function.
