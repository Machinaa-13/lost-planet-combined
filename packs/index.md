# System packs (LP2 game functions by system)

Chris 2026-11-06: group all the functions in sections and pass them to whoever works on what. A teammate gets its pack instead of hunting through Ghidra. Regenerate: `python work\packs\packs.py` (after names change).
Decompiles for a pack: `work\packs\pack.ps1 -System <slug> -For <teammate>` (main project, read-only, into scratch).

Coverage: **36129 of 41001** game functions (88%) have a system, 712 are shared utility code, 4160 have none yet (before: 19678 by class namespace, 22041 with function_map.csv's subsystem column).

| pack | system | functions | high | medium | low | named | DLL touches | engine note |
|---|---|---|---|---|---|---|---|---|
| [camera](camera.md) | Camera | 339 | 295 | 28 | 16 | 320 | 31 | camera.md |
| [input](input.md) | Input | 245 | 215 | 14 | 16 | 226 | 11 | input.md |
| [hud](hud.md) | HUD | 445 | 420 | 16 | 9 | 427 | 14 | hud-flash.md |
| [ui](ui.md) | UI/Flash (menus) | 2847 | 2456 | 86 | 305 | 2594 | 56 | hud-flash.md |
| [effects](effects.md) | Effects | 1207 | 1094 | 76 | 37 | 1066 | 19 | effects.md |
| [collision](collision.md) | Collision/Havok glue | 1602 | 1429 | 65 | 108 | 1441 | 40 | collision.md, physics-havok.md |
| [motion](motion.md) | Motion/Animation | 477 | 369 | 78 | 30 | 451 | 5 | units-and-characters.md, ../motion.md |
| [vs](vs.md) | Vital Suits | 4075 | 3813 | 77 | 185 | 3298 | 31 | vital-suits.md |
| [player-move](player-move.md) | Player movement | 434 | 407 | 19 | 8 | 371 | 25 | units-and-characters.md, ../sprint.md |
| [player](player.md) | Player | 639 | 552 | 2 | 85 | 518 | 37 | units-and-characters.md |
| [weapons](weapons.md) | Weapons | 3448 | 3146 | 144 | 158 | 3065 | 55 | weapons.md |
| [enemy](enemy.md) | Enemy | 5324 | 4667 | 25 | 632 | 4435 | 71 | units-and-characters.md |
| [objects](objects.md) | Stage objects (uOm) | 4422 | 4344 | 17 | 61 | 4285 | 42 | units-and-characters.md |
| [ai](ai.md) | AI | 2178 | 1988 | 23 | 167 | 1932 | 61 | ai-and-think.md |
| [mission](mission.md) | Mission FSM | 786 | 724 | 14 | 48 | 708 | 3 | game-state.md |
| [area](area.md) | Area loading | 1873 | 1674 | 72 | 127 | 1571 | 118 | areas-and-loading.md |
| [rendering](rendering.md) | Rendering | 1658 | 1467 | 70 | 121 | 1532 | 34 | rendering.md |
| [sound](sound.md) | Sound | 1015 | 885 | 48 | 82 | 900 | 47 | sound.md |
| [network](network.md) | Network | 1986 | 1055 | 503 | 428 | 1764 | 9 | network.md |
| [save](save.md) | Save | 127 | 68 | 22 | 37 | 113 | 5 | save.md |
| [core](core.md) | MT core/Resources | 1002 | 889 | 5 | 108 | 905 | 28 | mt-core.md, resources.md |
| [lp1-glue](lp1-glue.md) | LP1 port glue | 471 | 356 | 31 | 22 | 454 | 471 | lp1.md |
| [shared](shared.md) | Shared utility code | 712 | 0 | 0 | 0 | 463 | 51 |  |
| [none](none.md) | No system yet | 4160 | 0 | 0 | 0 | 2170 | 35 |  |

Confidence: high = the function's class (namespace / vtable) is in the system; medium = its name, a singleton it uses or its strings say so, or 2+ callers all in the system; low = one caller, callee-only or majority guesses.
Method and rules: `classify.py` (CLASS_RULES / NAME_RULES / STRING_RULES). `systems.csv` = one row per function.
