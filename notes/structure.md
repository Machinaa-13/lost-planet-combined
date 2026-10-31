# Structure recovery (job 02)

Date: 2026-10-30. All six steps done, committed in `work\` (7 commits). Data is in `work\structure\`.
Ghidra backups taken first: `ghidra-backups\LP2-before-structure-2026-10-30` and `ghidra-backups\LP1-before-structure-2026-10-30`.
The runner is `python py\run_structure.py`, resumable through `work\structure\progress.json` and `work\STOP`.

## Summary

| | Result |
|---|---|
| Class layouts | 3,545 Ghidra structs with inheritance (parent embedded at +0); 11,685 named fields placed; `this` typed on 18,668 methods |
| Fields recovered | 18,866 properties introduced by 993 classes: 11,940 direct fields, 2,161 getter/setter properties, 4,765 group/event markers |
| Byte coverage | 29.9% of the bytes these classes add (3.18 of 10.63 MB). Median class 55% (p25 20%, p75 86%) |
| Singletons | 55 globals named `g_<class>` and typed (28 high, 24 medium, 3 low confidence) |
| Core API | 42 names and signatures (MtDTI, CRC32, property list, allocators, `sResource::getResource`/`releaseResource`, area-table accessors); MtDTI/MtProperty/MtAllocator/AreaEntry types; all 3,545 `<Class>::DTI` typed `MtDTI` |
| Type IDs | `type_ids.csv`: 3,545 classes, ID, source, resource extension (141 of 150 resource classes). All 24 files in `aArea_1_01_v` mapped |
| Area table | 194 entries, count read from code. Fields decoded. `area_table.csv` |
| LP1 | Same MtDTI scheme. Discovery took it to 24,056 functions (+8,585), 1,467 classes. Campaign and stage tables found |

Decompiled output now reads like this:

```
void __thiscall sCamera::vfunc_05(sCamera *this)       ...  (this->mBGColor).rgba = 0xff404040;
uint __thiscall sPlanetArea::findAreaIndex(sPlanetArea *this, uint episode, uint chapter)
    ... puVar2 = &g_areaTable[0].chapter; ... g_sGameManager->mEpisodeNo ...
```

## 1. Class layouts from `createProperty`

**Method: emulation.** Slot 3 is renamed `createProperty` (1,286 functions). Each distinct body (1,290) is run in Ghidra's p-code emulator (`EmuProps.java`):
- `this` is a fake object whose first dword is the class's real vtable.
- Every call to `MtPropertyList::add` (`0x0045AA80`) is trapped and the 0x28-byte descriptor read out, then the call returns without running.
- The property pool allocator (`0x0078F6C0`) is hooked, because some bodies inline the add and call it directly.
- Calls through null pointers get a faked return 0, at most 64 times per run.

I chose this over decompiling and regex because many bodies loop, build names, or call their parent's `createProperty` first, and emulation follows all of that for free.

- 1,283 of 1,290 runs completed (7 stopped early on a tail jump through a null vtable; the fields up to that point are kept).
- A class's own fields are its run minus its nearest ancestor's run (multiset on name, type, offset, attr).
- A field registered by a child but lying inside an ancestor's byte range goes to that ancestor's struct.

**MtProperty descriptor (0x28):** +00 name, +04 u16 type, +06 u16 attr (0x80 = through getter/setter), +08 owner, +0C address or getter, +10 array count, +14 setter, +20/+24 list links.

**Type enum** (checked against field-name prefixes such as `mIs*` bool and `mp*` pointer):

| Codes | Types |
|---|---|
| 1 / 2 | embedded class / class pointer |
| 3 | bool |
| 4–11 | u8, u16, u32, u64, s8, s16, s32, s64 |
| 12 | f32 |
| 14 / 32 | MtString* / char* |
| 15–22 | color, point, size, rect, matrix, vector3, vector4, quaternion |
| 24 / 28 | events |
| 25 / 26 / 27 / 31 | group, page begin, page end, group end (no storage) |
| 33 / 34–36 | time / float2–4 |
| 40 / 57 | ease curve / hermite curve |
| 42–50, 60 | geometry: line segment, sphere, capsule, aabb, obb, cylinder, triangle, line segment ×4 |
| 55 / 64 | rangef / vector2 |
| 0x80 | resource pointer |

Most common field types: f32 2,332, u32 2,015, u8 1,918, bool 1,422.

**Structs.** They live where Ghidra looks for class structs (`/sCamera`, `/sCamera/Viewport`…), so `__thiscall` methods get `this` typed automatically.
- Helper value types sit under `/MT`: `MtVector3` (16 bytes), `MtMatrix`, `MtColor`, `MtAABB`, …
- Embedded class fields are typed when a nested class of the owner, or a uniquely named class, fits the element size (153 cases, e.g. `sCamera::mViewport` = `sCamera::Viewport[8]`, `sPad::mPad` = `sPad::Pad[2]`). The rest are `undefined1[n]` with the field name.
- Dropped: 241 overlapping fields, 13 beyond the object, 1 running past the end.

**Coverage (`class_layouts.csv`):**
- Of 1,905 classes that add bytes to their parent, 993 register properties. The other 813 add 265 KB with no reflection, mostly small helpers and abstract bases.
- Unknown bytes are dominated by huge managers that keep big arrays unreflected: `sRender` 4.47 MB, `sPlanetNetwork` 0.96 MB, `sGameManager` 315 KB (although it registers 3,907 fields), `sSound` 269 KB, `sShader2` 236 KB.
- Examples: `sCamera` 99%, `uCtrlCamera` 98% (63 fields), `sPlanetPad` 26%, `uVitalSuit` 19%, `sPlanetArea` 17%.

**Confidence:** high for name, type, offset and count of direct fields, which are exact values the game passes. Medium for the size of embedded classes inferred from gaps.

## 2. Singletons (`singletons.csv`)

There are three sources:
- **E**: emulate each top-level `s*` class's `newInstance` with a fake MT allocator, then list the `.data` dwords holding `this`.
- **S**: static `mov [global], <this-reg>` in the ctor.
- **D**: the dtor clears the global.
- **H** (naming rule, not a source): a global gets the type of the single concrete subclass when there's exactly one.

Each global is typed `<instance class> *`.

| Global | Name | | Global | Name |
|---|---|---|---|---|
| 0x018D08AC | g_sMain (sPlanetMain) | | 0x018DE7E4 | g_sPlanetCollision |
| 0x018D0CC0 | g_sApp | | 0x018DE7F0 | g_sPlanetEffectVFR |
| 0x018D0CC8 | g_sPlanetRender | | 0x018DE7F4 | g_sPlanetPad |
| 0x018D0CCC | g_sPlanetResource | | 0x018DE7F8 | g_sSound (sPlanet2Sound) |
| 0x018D0CD0 | g_sPlanetUnit | | 0x018DE7FC | g_sAI (sPlanetAI) |
| 0x018D0CD4 | **g_sPlanetArea** | | 0x018DE818 | g_sPlanetShader |
| 0x018D0CD8 | g_sPlanetTool | | 0x018DE828 / 82C | g_sPlanetMouse / g_sPlanetKeyboard |
| 0x018D0CDC | **g_sCamera** | | 0x018E0860 | g_sPlanetFlash |
| 0x018D0CE0 | g_sPlanetScene | | 0x018E086C | g_sPlanetMain |
| 0x018520C0 | **g_sGameManager** | | 0x01852144 | g_sPlanetNetwork |
| 0x01852850 | **g_sNetRuleMediator** (low: dtor clear only) | | 0x01851EA8 / ECC / EF0 | g_sAreaHit / g_sAreaSet / g_sAreaTerritory |

There are 55 in total; the CSV lists all with evidence. The most-referenced are `g_sMain`, `g_sGameManager`, `g_sPlanet2Sound`, `g_sPlanetEffectVFR` and `g_sPlanetFlash` (1,800–4,000+ references each).
Not found: `sPlanetStorage`, `sPlanetConfig` instance type, `sGameManager` subclasses. Some systems may be reached only through `sMain`.

## 3. MtDTI and core API (`core_api.tsv`)

| Address | Name | Notes |
|---|---|---|
| 0x0078F840 | `MtDTI::MtDTI(name, parent, size, id, flag)` | |
| 0x0078F910 | `MtDTI::findByName(name, root)` | |
| 0x00791410 | `mt_crc32(str, init)` | |
| 0x006DF060 / 0x004A5540 | `MtDTI::dtor` / `MtDTI::newInstance` | base versions; newInstance returns null |
| 0x01224E1D | `_purecall` | |
| 0x0053ACD0 | `mt_nullsub_ret4` | |
| 0x0045AA80 | `MtPropertyList::add` | |
| 0x0078F6C0 | `MtProperty::allocFromPool` | |
| 0x00791580 / 0x007914D0 | custom-type property ctors | |
| 0x0078DEC0 | `mt_alloc(size)` | through `g_pDefaultAllocator` `[0x0184E3E0]` |
| `[0x0184FBD8]` | `g_pObjectAllocator` | every newInstance: vtable +0x14 `alloc(size, 0x10)` |
| 0x0049FE10 | **`sResource::getResource(MtDTI* type, path, flags)`** | slot 11; refcount at +0x44 |
| 0x0049E4A0 | **`sResource::releaseResource(res)`** | slot 13 |
| 0x0049D2F0 | `mt_releaseResource` | |
| 0x00F8E6D0… | `cResMan` ctor, `loadModel`, `loadSe`, `clear` | per-unit resource helper |
| 0x00F95BE0 | `MtObject::MtObject` | |

Globals: `g_MtDTI_root` 0x018503B4, `g_MtDTI_hash[256]` 0x018D1F28, `g_mt_crc32_table`, and the property pool, lock and free list.
Not done: MtString (no DTI class; its helpers weren't among the most-called).

## 4. Type IDs (`type_ids.csv`, `aArea_1_01_v-types.md`)

A teammate agent did this step by reading the exe directly; I spot-checked its CRCs and extensions.
- WC's finding holds for all of them: archive and XFS type numbers are `CRC32(name) & 0x7FFFFFFF`. CRC classes match the DTI for all 1,694, and no two classes share an ID.
- **No resource class has an explicit ID**, so archive type numbers are always the name CRC.
- The resource extension is **vtable slot 6** (`mov eax, "ext"; ret`): 141 of 150 resource classes, 133 distinct strings (`osf`, `fsm`, `ahl`, `asl`, `sbc`, `hkx`, `way`, `ibl`, `mod`, `tex`, `arc`, …).
- `aArea_1_01_v`: 24 of 24 files mapped (10 fsm, 6 osf, 2 sbc, 2 hkx, 1 each way/ibl/asl/ahl). 208 XFS class hashes, 37 distinct, all matched.
- **Explicit IDs** (1,851 classes, only concrete unit, think and net classes) are structured. Confirmed over each whole family:
  - Byte 0 is the category: 01 Hm, 02 Vs, 03 Ak, 04 Wp, 05 Shell, 06 Om, 07 event model, 08 uHmCustom, 10 uCtrl, 18 ThinkPl, 1A ThinkEm, 1B ThinkOm, 1D ThinkNetPuppet, 40–43 cNet.
  - Byte 1 is the model number (uHm 103/103, uAk 84/84, uWp 70/70, uVs 149/150); uOm uses bytes 1–2.
  - Think classes carry unit category + model, so a think class maps to its unit class for 981 of 988.
  - The OSF (ObjSet) files store these explicit IDs, e.g. `cThinkOm7103` = `0x1B067103`.

## 5. Area table (`area_table.csv`, typed `g_areaTable` in Ghidra)

- **Size: 194 entries.** `sPlanetArea::sPlanetArea` (0x0083D9A0) stores 0xC2 at +0x3864 and every accessor loops to it. Past entry 193 the bytes are weapon-model paths.
- Entry 0 is `err`. Entry 193 is all `FF` and points at `aArea_1_01` (the default).
- **16-byte entry:**

| Offset | Field | Status |
|---|---|---|
| +0 | flags: 0x80 part start, 0x40 prologue, 0x20 epilogue, low 4 bits position in part | 0x80, 0x20 and 0x0F confirmed by `findPartStart`, `findEpilogue`, `getPosInPart`; 0x40 inferred |
| +1 | episode | confirmed |
| +2 | part (chapter group) | confirmed by `findByEpisodePart` |
| +3 | chapter | confirmed |
| +4 | link bytes (part, has-previous, next position / `FF` last, flag) | inferred |
| +8 | info bytes; byte 3 = 1 on cutscene-only areas | inferred |
| +C | `aArea_*` class name | confirmed |

- Contents: 76 tutorial, 85 campaign (ep1 15, ep2 12, ep3 7, ep4 14, ep5 7, ep6 30), 16 online, 3 Bloody, 9 ST, OP/EN/BE 1 each.
- `aArea_TUTOREAL_76` and `aArea_ONLINE_11` are in the table but have no class in the exe.
- Named: `sPlanetArea::requestArea` (0x0083B7A0), `findAreaIndex`, `getEpisodeChapter`, `getPosInPart`, `findPartStart`, `findPartEnd`, `isCurrentPartStart`, `findEpilogue`, `findByEpisodePart`.

**aEpisodeBase / aGame conflict: resolved.**
- `0x013855C8` is aEpisodeBase's vtable: slot 4 is `aEpisodeBase::getDTI`, and all 15 `aEpisode_*::newInstance` store it as the base vtable.
- cArea-family vtables have a **second DTI-returning virtual at slot 9**. cArea returns its own DTI there; aEpisodeBase returns `&aGame::DTI`, which is probably the scene to return to.
- The scanner had taken that slot as aGame's `getDTI`. It now requires `getDTI` at slot 4. That fixed **16 vtables**: aGame → `0x013867CC`, the 13 `aEpisode_*`, aLobby, and cNetActHm (which had pointed into `.data`).
- This also corrects job 01's caveat: cArea really has 11 slots.

## 6. LP1 first pass (`structure\lp1\`)

> **Correction (job 05): LP1 type IDs are not CRC32.** LP1's MtDTI hash (`0x0063F5F0`) is MT19937-based (found in job 04 track A, `mtlib.lp1_type_id()`). Job 02's `lp1\dti.csv` had filled `type_id` with LP2's CRC for the 836 name-derived IDs. Those values were wrong; they are now recomputed (`py\lp1_fix_type_ids.py`, `id_source = lp1hash(name)`) and cross-checked 836/836 against `work\lp1-port\lp1_type_ids.csv`. The 631 explicit IDs were always right. Also: LP1's resource load is vtable slot 8 (LP2: slot 9), and its extension getter (slot 6) returns a pointer to the string.

- **Same scheme.** MtDTI ctor `0x0063F440`, the same five-push init + DTI vtable store + `atexit` (`0x00ADB40B`), and `getDTI` at slot 4 for all 1,453 classes with a vtable. MtObject's DTI is built inline at `0x00B218F0` instead of through the ctor.
- **Discovery:** 15,471 → **24,056** functions (+8,585), the same vtable-only blind spot as LP2.
- **Classes: 1,467** (plus MtObject), 816 sharing a name with LP2. 631 use explicit IDs.
- **No per-chapter area classes in LP1**, only 11 `a*` scenes (`aPlanetGame`, `aPlanetDemo`, `aInit`, …).
  - Systems: `sArea` (DTI 0x00DA6980, size 0x384C as in LP2, vtable 0x00C4E1A4), `sAreaManager` (← sAreaBase, vtable 0x00B46EDC), `sAreaSet`, `sAreaHit`, and `sFSM` (vtable 0x00C2A070).
- **LP1's area table equivalent:** the campaign flow table at **0x00B57D58**, 57 × 12 bytes.
  - Record: name pointer, stage-list pointer, kind, stage code, mission/part code, sequence number.
  - Kinds: 0 cutscene, 3 mission, 1/2 mission part, 7 prologue, 10 final part.
  - Contents: Mission00–11 (with `_0`/`_1` halves), InterMission01–11, `dNNxNN` demos, StaffRoll.
  - Each mission points at its stage list: **30 stages**, e.g. Mission02 → Stage102 105 106 121 124 123.
  - Mission-select labels are at 0x00B58138, debug stages at 0x00B57A00.
- Rows are in `mission_tables.csv`. Nothing in LP1 was named or tagged.

## Surprises

1. **MT's reflection gives exact layouts for ~1,000 classes**, including the camera (uCtrlCamera 98%), pad and keyboard state (`sPlanetPad`'s 256-key arrays, mouse position and buttons), and game state (`sGameManager` has 3,907 registered fields, `mEpisodeNo`, `mAreaNo`…).
2. Resource lookup is one call: `g_sPlanetResource->getResource(&rXxx::DTI, path, flags)`. Loaders for new content (LP1 files) can use the same entry point.
3. LP1 and LP2 organise campaigns differently: LP2 has one class per chapter plus a table, LP1 has missions → stage lists. Porting LP1 content means turning LP1 missions into LP2-style area entries, or teaching `sPlanetArea` a second table.
4. The explicit IDs in OSF files are unit and think-class IDs, so enemy placement files name their AI and unit classes directly. That's the hook for "varied human enemies".

## What I'd do next

1. **Field types for `classref`/`resource` pointers.** The emulated descriptors don't say the target class. Recover it from the getter/setter or from a DTI argument where present, so `mp*` fields become typed pointers.
2. **Unreflected regions of the big managers** (`sRender`, `sPlanetNetwork`, `sGameManager`, `sSound`): type them from their ctors by emulating them and tracking writes, as done for singletons.
3. **Re-run EmuProps after the vtable fix** for the 16 changed classes. The `aEpisode_*` `createProperty` assignment may shift slightly.
4. **OSF format:** now that the explicit-ID layout is known, decode ObjSet entries fully. That's enemy placement for co-op scaling.
5. **LP1 job 03:** name and apply structs on LP1 with the same scripts (the `createProperty` pattern needs checking in MT1), then decode its mission and stage loading path (`sAreaManager`, `sFSM`).

## Files

| File | What |
|---|---|
| `class_fields.csv` | Every property a class introduces: name, kind, type, offset, element size, count, getter/setter |
| `class_layouts.csv` | Per class: size, parent size, own bytes, covered and unknown bytes, `createProperty` status |
| `struct_plan.tsv` | What was applied to Ghidra (`ApplyStructs.java`) |
| `props_funcs.csv` | Per emulated `createProperty`: status, steps, property count (`props_raw.csv` is regenerable, kept out of git) |
| `singletons.csv`, `singletons_raw.csv`, `singletons_static.csv` | Singleton globals and evidence |
| `core_api.tsv` | Core API names, signatures, globals (applied by `ApplyGlobals.java`) |
| `type_ids.csv`, `aArea_1_01_v-types.md` | Type IDs, extensions, archive mapping, explicit-ID layout |
| `area_table.csv` | LP2 area table, decoded |
| `lp1\dti.csv`, `lp1\mission_tables.csv`, `lp1\stage_tables.csv`, `lp1\discover-report.txt` | LP1 first pass |
