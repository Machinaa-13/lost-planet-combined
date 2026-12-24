# System packs (LP2 game functions by system)

Chris 2026-11-06: group all the functions in sections and pass them to whoever works on what. A teammate gets its pack instead of hunting through Ghidra. Regenerate: `python work\packs\packs.py` (after names change).
Decompiles for a pack: `work\packs\pack.ps1 -System <slug> -For <teammate>` (main project, read-only, into scratch).

Coverage: **36176 of 41001** game functions (88%) have a system, 676 are shared utility code, 4149 have none yet (before: 19754 by class namespace, 22041 with function_map.csv's subsystem column).

| pack | system | functions | high | medium | low | named | DLL touches | engine note |
|---|---|---|---|---|---|---|---|---|
| [camera](camera.md) | Camera | 339 | 296 | 28 | 15 | 322 | 31 | camera.md |
| [input](input.md) | Input | 245 | 215 | 14 | 16 | 226 | 11 | input.md |
| [hud](hud.md) | HUD | 447 | 422 | 16 | 9 | 429 | 14 | hud-flash.md |
| [ui](ui.md) | UI/Flash (menus) | 2843 | 2457 | 84 | 302 | 2597 | 57 | hud-flash.md |
| [effects](effects.md) | Effects | 1211 | 1108 | 69 | 34 | 1112 | 19 | effects.md |
| [collision](collision.md) | Collision/Havok glue | 1609 | 1440 | 62 | 107 | 1460 | 42 | collision.md, physics-havok.md |
| [motion](motion.md) | Motion/Animation | 478 | 370 | 78 | 30 | 456 | 5 | units-and-characters.md, ../motion.md |
| [vs](vs.md) | Vital Suits | 4084 | 3827 | 72 | 185 | 3325 | 32 | vital-suits.md |
| [player-move](player-move.md) | Player movement | 434 | 407 | 19 | 8 | 372 | 25 | units-and-characters.md, ../sprint.md |
| [player](player.md) | Player | 643 | 555 | 3 | 85 | 533 | 39 | units-and-characters.md |
| [weapons](weapons.md) | Weapons | 3455 | 3151 | 148 | 156 | 3099 | 58 | weapons.md |
| [enemy](enemy.md) | Enemy | 5325 | 4694 | 21 | 610 | 4476 | 77 | units-and-characters.md |
| [objects](objects.md) | Stage objects (uOm) | 4423 | 4346 | 17 | 60 | 4288 | 42 | units-and-characters.md |
| [ai](ai.md) | AI | 2182 | 1996 | 21 | 165 | 1947 | 62 | ai-and-think.md |
| [mission](mission.md) | Mission FSM | 786 | 724 | 14 | 48 | 708 | 3 | game-state.md |
| [area](area.md) | Area loading | 1875 | 1676 | 72 | 127 | 1577 | 119 | areas-and-loading.md |
| [rendering](rendering.md) | Rendering | 1656 | 1474 | 68 | 114 | 1541 | 34 | rendering.md |
| [sound](sound.md) | Sound | 1019 | 888 | 49 | 82 | 904 | 47 | sound.md |
| [network](network.md) | Network | 1989 | 1057 | 504 | 428 | 1766 | 9 | network.md |
| [save](save.md) | Save | 127 | 68 | 22 | 37 | 113 | 5 | save.md |
| [core](core.md) | MT core/Resources | 1006 | 892 | 4 | 110 | 920 | 29 | mt-core.md, resources.md |
| [lp1-glue](lp1-glue.md) | LP1 port glue | 479 | 362 | 31 | 23 | 462 | 479 | lp1.md |
| [shared](shared.md) | Shared utility code | 676 | 0 | 0 | 0 | 474 | 53 |  |
| [none](none.md) | No system yet | 4149 | 0 | 0 | 0 | 2175 | 35 |  |

Confidence: high = the function's class (namespace / vtable) is in the system; medium = its name, a singleton it uses or its strings say so, or 2+ callers all in the system; low = one caller, callee-only or majority guesses.
Method and rules: `classify.py` (CLASS_RULES / NAME_RULES / STRING_RULES). `systems.csv` = one row per function.
