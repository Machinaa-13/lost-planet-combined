# System packs (LP2 game functions by system)

Chris 2026-11-06: group all the functions in sections and pass them to whoever works on what. A teammate gets its pack instead of hunting through Ghidra. Regenerate: `python work\packs\packs.py` (after names change).
Decompiles for a pack: `work\packs\pack.ps1 -System <slug> -For <teammate>` (main project, read-only, into scratch).

Coverage: **34184 of 41001** game functions (83%) have a system, 1479 are shared utility code, 5338 have none yet (before: 12118 by class namespace, 22041 with function_map.csv's subsystem column).

| pack | system | functions | high | medium | low | named | DLL touches | engine note |
|---|---|---|---|---|---|---|---|---|
| [camera](camera.md) | Camera | 290 | 182 | 33 | 75 | 152 | 28 | camera.md |
| [input](input.md) | Input | 249 | 130 | 63 | 56 | 82 | 6 | input.md |
| [hud](hud.md) | HUD | 196 | 176 | 15 | 5 | 110 | 12 | hud-flash.md |
| [ui](ui.md) | UI/Flash (menus) | 2657 | 947 | 597 | 1113 | 525 | 25 | hud-flash.md |
| [effects](effects.md) | Effects | 1143 | 407 | 698 | 38 | 217 | 5 | effects.md |
| [collision](collision.md) | Collision/Havok glue | 1398 | 670 | 497 | 231 | 441 | 11 | collision.md, physics-havok.md |
| [motion](motion.md) | Motion/Animation | 443 | 257 | 130 | 56 | 185 | 1 | units-and-characters.md, ../motion.md |
| [vs](vs.md) | Vital Suits | 3755 | 3230 | 131 | 394 | 1320 | 1 | vital-suits.md |
| [player-move](player-move.md) | Player movement | 348 | 339 | 2 | 7 | 199 | 9 | units-and-characters.md, ../sprint.md |
| [player](player.md) | Player | 571 | 429 | 0 | 142 | 66 | 10 | units-and-characters.md |
| [weapons](weapons.md) | Weapons | 2696 | 2257 | 35 | 404 | 785 | 5 | weapons.md |
| [enemy](enemy.md) | Enemy | 4771 | 3182 | 26 | 1563 | 1402 | 20 | units-and-characters.md |
| [objects](objects.md) | Stage objects (uOm) | 3886 | 3595 | 47 | 244 | 2094 | 17 | units-and-characters.md |
| [ai](ai.md) | AI | 2097 | 1368 | 149 | 580 | 856 | 17 | ai-and-think.md |
| [mission](mission.md) | Mission FSM | 594 | 490 | 7 | 97 | 357 | 2 | game-state.md |
| [area](area.md) | Area loading | 2039 | 1445 | 260 | 334 | 951 | 25 | areas-and-loading.md |
| [rendering](rendering.md) | Rendering | 2091 | 973 | 347 | 771 | 728 | 8 | rendering.md |
| [sound](sound.md) | Sound | 1040 | 456 | 283 | 301 | 320 | 15 | sound.md |
| [network](network.md) | Network | 2140 | 644 | 843 | 653 | 433 | 9 | network.md |
| [save](save.md) | Save | 100 | 30 | 22 | 48 | 29 | 6 | save.md |
| [core](core.md) | MT core/Resources | 1680 | 419 | 856 | 405 | 323 | 26 | mt-core.md, resources.md |
| [lp1-glue](lp1-glue.md) | LP1 port glue | 114 | 77 | 13 | 5 | 80 | 114 | lp1.md |
| [shared](shared.md) | Shared utility code | 1479 | 0 | 0 | 0 | 52 | 27 |  |
| [none](none.md) | No system yet | 5338 | 0 | 0 | 0 | 602 | 4 |  |

Confidence: high = the function's class (namespace / vtable) is in the system; medium = its name, a singleton it uses or its strings say so, or 2+ callers all in the system; low = one caller, callee-only or majority guesses.
Method and rules: `classify.py` (CLASS_RULES / NAME_RULES / STRING_RULES). `systems.csv` = one row per function.
