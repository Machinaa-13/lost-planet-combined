# OSF (rObjSet) — LP2 enemy / object placement

Track B of job 03. Date: 2026-10-30.

## Result

| Item | State |
|---|---|
| Converter | `tools\osf\osf.py` (+ `OSF convert (drag here).bat`, `osf_classes.csv`). Source in `work\osf\`. Python 3 standard library only. |
| OSF → JSON | Class names resolved, every byte kept (zero padding only written when non-zero). |
| JSON → OSF | Group table and unit list are rebuilt from the records the same way the game's own exporter does it, so edits (move, add, delete, regroup) need no bookkeeping. |
| Self-test | **243 / 243 OSF files rebuild byte-for-byte** (all ObjSet files of the 72 numbered campaign chapters 1_01 … 6_28). `python osf.py selftest <folder>` or drag a folder onto the .bat. |
| Layout | Fully mapped. Every byte of every sample is accounted for. Field mapping **confirmed from code**: the game's OSF writer (rObjSetXml export, see "Code") copies each in-memory `cObjSetDataBase` field to a fixed file offset, and those memory offsets match the reflected field names. |

Usage:

```
python osf.py aArea_1_01_em.711BD05E       -> aArea_1_01_em.711BD05E.json
python osf.py aArea_1_01_em.711BD05E.json  -> aArea_1_01_em.711BD05E.rebuilt   (original never overwritten)
python osf.py selftest source-files\LP2    -> "selftest: 243 / 243 OSF files rebuilt byte-for-byte"
```

Extra samples copied (read-only from Steam) and unpacked with ARCtool into `source-files\LP2\`: all 72 `arcXmlTmpPC\variable\aArea_<ep>_<ch>_v.arc`, plus `arcXmlTmpPC\aArea_1_01/1_02/4_08/4_10/6_19.arc` (for their `Tool\ScrList`, see "Which files load") and `arcLp2Xml\autoArc\aArea_1_01.arc` (nothing relevant in it).

## File layout

All little-endian. Magic `OSF\0`, version `0x20090728` (a date) in all 243 files.

```
0x00  header (0x30 bytes)
0x30  Hm records  (count[0] x 0x130)
      Vs records  (count[1] x 0x140)
      Ak records  (count[2] x 0x120)
      Om records  (count[3] x 0x120)
      Wp records  (count[4] x 0x120)
      group table (poolWords x u32)
      unit list   (unitCount x u32)
EOF
```

### Header

| Off | Type | Field | Notes | Conf. |
|---|---|---|---|---|
| 0x00 | char[4] | magic | `OSF\0` (checked by the loader) | code |
| 0x04 | u32 | version | `0x20090728` (checked by the loader) | code |
| 0x08 | u16[5] | counts | Hm, Vs, Ak, Om, Wp record counts | code |
| 0x12 | u16 | poolWords | size of the group table in u32 words | code |
| 0x14 | u16 | unitCount | entries in the unit list | code |
| 0x16 | 26 bytes | — | not written by the exporter, zero | code |

### Group table (`mControlData[128]`, `cControlData`)

u32 words: 128 offsets (in words, from the start of the table; the first is always 128), then per group `mNumber`, `mInterval`, `count`, then `count` members. A member is `(kind << 16) | index`: kind 0 Hm … 4 Wp, index = position in that record array of this file. The exporter fills group *g* with every record whose `group` is *g*, in array order Hm, Vs, Ak, Om, Wp. `mNumber` / `mInterval` are 0 in all 31,104 groups of the samples (names from reflection; probably "spawn N at a time / every T" but unused in shipped data — **guess**).

### Unit list

u32 explicit class IDs of every record's unit class (`unit.class`), first-appearance order, Hm → Wp, duplicates removed. The exporter does not look at `unit.enable`. Arm/shoulder weapons are not listed. Looks like a preload list (**guess** on use; content confirmed by code).

### Record (common 0x120 bytes, `cObjSetDataBase`)

"mem" = offset of the same field inside the in-memory `cObjSetDataBase` / sub-object (from `work\structure\class_fields.csv`). Bytes not listed are never written by the exporter (zero in all samples). JSON key in the last column.

| Off | Type | mem | Reflected name | Meaning | JSON |
|---|---|---|---|---|---|
| 0x00 | u32 | +0x04 | (used/kind) | array the record belongs to: 0 Hm, 1 Vs, 2 Ak, 3 Om, 4 Wp (the editor uses it as "slot in use") | implicit |
| 0x04 | s32 | +0x08 | `groupNo` | group 0..127 (index into the group table) | `group` |
| 0x08 | u32 | +0x0C | `controlStatus` | 3 for Hm/Ak, 5 for Om, 0 for Wp, 0 or 3 for Vs (0 ≈ unmanned VS). Meaning **unknown** | `controlStatus` |
| 0x0C | u8 | +0x14 | `mUctrlParam.mIsEnable` | has a controller | `control.enable` |
| 0x0D | u8 | +0x15 | `mUctrlParam.mId` | controller kind = byte 1 of the `uCtrl*` ID: 08 uCtrlEnemy, 20 uCtrlOm | `control.ctrl` |
| 0x10 | u32 | +0x18..1B | `thinkKind/Type/Id/Group` | think (AI) class, explicit ID, e.g. `0x1A030D00` cThinkEmAk0D | `control.think` |
| 0x14 | u8 | +0x1C | `mIsBoss` | boss flag (24 records) | `control.boss` |
| 0x18 | u8 | +0x28 | `mUcharParam.mIsEnable` | | `unit.enable` |
| 0x19 | u8×3 | +0x29..2B | `mGroup, mId(HEX), mType(HEX)` | unit class = `group<<24 \| id<<16 \| type<<8`, e.g. `03 0D 00` uAk0D | `unit.class` |
| 0x1C | u8 | +0x2C | `mKind(HEX)` | variant 0..6 (not part of the class ID) | `unit.kind` |
| 0x20 | u8 | +0x34 | `mUcharParent.mIsEnable` | attached to a parent | `parent.enable` |
| 0x24 | s32 | +0x38 | `mParentObjSetId` | parent's array (0 Hm … 4 Wp) | `parent.objSetId` |
| 0x28 | s32 | +0x3C | `mParentSetNo` | parent's `id` (+0x110); can point into another OSF of the same area (e.g. `_common` → `_em`) | `parent.setNo` |
| 0x2C | s32 | +0x40 | `mParentJntNo` | joint on the parent, -1 none (e.g. VS turrets on joints 59–66 of an Akrid in 4-08) | `parent.jntNo` |
| 0x30 | u8×5 | +0x48..4C | `mUcharGoalTargetOutlineFilter`: `mIsEnable, mSetType, mSetCkNum, mClrType, mClrCkNum` | objective outline highlight, set/clear conditions | `outline.*` |
| 0x40 | f32×3 (+0) | +0x50 | `mPosition` | world position (w written as 0) | `position` |
| 0x50 | f32×3 (+0) | +0x60 | `mAngle` | rotation in **degrees** (x, y, z; y = heading) | `angle` |
| 0x60 | f32×3 (+0) | +0x70 | `mScale` | 1,1,1 normally | `scale` |
| 0x70 | u8 | +0x120 | `mSetSplit` | 0 in all samples | `setSplit` |
| 0x71 | u8 | +0x121 | `mSetPS3` | 1 on 555 records (mostly Om); effect on PC **unknown** | `setPS3` |
| 0x74 | u32×16 | +0x84 | `mUserData[0..15]` | per-think-class parameters (meaning per class unknown; 1-01 Akrid have small values like `[0, 3, 6, 0, 2500, 0 …]`) | `userData` |
| 0xC0 | vec×5 | +0xD0 | `mUserPos[0..4]` | extra positions (patrol/target points), w = 0 | `userPos` |
| 0x110 | u32 | — | (slot) | slot number of the record in the editor's 512-entry array; rises within a kind, gaps = deleted slots. Referenced by `parent.setNo` | `id` |

`mSignInTool` (+0x122) is not exported.

### Hm extra (0x120..0x12F, `cHmSetData`)

| Off | mem | Name | JSON |
|---|---|---|---|
| 0x120 | +0x138 | `mRightArm` (enable, group, id, type, kind: 5 bytes like `unit`) | `rightArm` |
| 0x125 | +0x148 | `mLeftArm` | `leftArm` |
| 0x12A | +0x158 | `mReserve` (same 5-byte param, all zero) | `reserve` |
| 0x12F | +0x160 | `mCrossNo` (u8: 0,1,3,4,8,9) | `crossNo` |

### Vs extra (0x120..0x13F, `cVsSetData`)

| Off | mem | Name | JSON |
|---|---|---|---|
| 0x120 / 0x125 / 0x12A / 0x12F | +0x138/0x148/0x158/0x168 | `mRightArm`, `mLeftArm`, `mRightShoulder`, `mLeftShoulder` (5 bytes each) | same names |
| 0x134 | +0x170 | `mRiderParam` s32. The exporter converts 0..511 from an Hm slot to the compact Hm index of the file; ≥ 512 is kept as is. Samples only have -1 or 1001..1053 (a rider code, meaning **unknown**) | `riderParam` |
| 0x138 | +0x174 | `mAkRiderParam` s32: an Akrid class ID (uAk68, uAk6b) or -1 | `akRiderParam` |

### Class IDs

Think, unit and controller classes are explicit MT IDs (see `work\structure\aArea_1_01_v-types.md`). The converter maps them to names through `osf_classes.csv` (1,851 explicit-ID classes, generated by `work\osf\make_class_table.py` from `type_ids.csv`). Of all IDs in the 243 files only 30 distinct values don't resolve; they stay hex (e.g. `0x1B068239`, used 100×: an Om think class not in this exe; `0x1A036607`: cThinkEmAk66 with thinkKind byte 07).

## JSON

One object per file: `version`, then `sets` with five lists `Hm`, `Vs`, `Ak`, `Om`, `Wp`. Each record has the keys from the tables above. `#` is the array index, for reading only (the writer ignores it). Small sub-objects are on one line:

```json
{"#": 0, "group": 11, "controlStatus": 3,
 "control": {"enable": 1, "ctrl": "uCtrlEnemy", "think": "cThinkEmAk0D", "boss": 0},
 "unit": {"enable": 1, "class": "uAk0D", "kind": 2},
 "parent": {"enable": 0, "objSetId": 0, "setNo": 0, "jntNo": -1},
 "position": [471.97015, -4832.5957, 33211.11], "angle": [80.0, 50.0, 0.0], ...  "id": 0}
```

Editing rules: classes can be written as names or hex (`"0x030D0000"`); floats are printed with the shortest text that gives the same float32. The group table and unit list are not in the JSON; they are rebuilt from `group` and `unit.class` (keys `groups` / `units` / `group_params` only appear if a file can't be rebuilt that way — none of the samples). Keep `id` unique and rising within a kind, because `parent.setNo` refers to it. Limits from the editor: 512 records per kind, groups 0..127.

## Which files load (and what "easy" / "extreme" are)

The ObjSet files of an area are listed in the area's script list `Tool\ScrList\aArea_<ep>_<ch>` (rScrList, XFS, entries `mType, mListName, mPara1..4`; it lives in `nativePC\arcXmlTmpPC\aArea_<ep>_<ch>.arc`, not in the `_v` arc):

| Chapter | mType 12 (loaded) | mType 25 | not used (mType 0 / not listed) |
|---|---|---|---|
| 1_01 | `_om`, `_em`, `_event` | `_em_easy` | `_scrset_om`, `_em_single`, `_em_ex` |
| 1_02 | `_wp`, `_em`, `_event`, `_om` | `_em_easy` | `_em_single`, `_om_SCR`, `_em_ex` |
| 4_08 | `_em` | `_em_easy` | `_em_1`, `_em_ex` |
| 4_10 | `_a_em` | `_em_easy` | `_em_ex` |
| 6_19 | `_em` | `_em_easy` | `_em_ex` |

So `_em_easy` is a separate, extra list loaded through its own entry type (25), on top of `_em`; `_em_ex` is **never referenced** and is **empty in all 58 chapters** that have one (counts 0/0/0/0/0, only the empty group table). That type 25 means "only on Easy" is the obvious reading of the name but is **not yet confirmed in code** (question 1 below).

Across all chapters, `_em_easy` holds only extra weapon pickups (1–25) and a few Om objects (uOm7103 ×51, uOm7113 ×8, uOm7100 ×6 over 54 files; usually one uOm7103) (think `cThinkOm7103`, placed at the origin or far below the map, e.g. y = -10000; the class is also used in normal sets of other chapters, purpose unknown). 4_07 / 4_08 / 4_09 add one empty VS each and 4_10 three (uVs9b, uVs75, uVs93, uVs96; no controller). No easy file adds or removes enemies.

## Chapter 1-01: normal / easy / extreme

| | normal (`_em`) | easy (`_em` + `_em_easy`) | extreme (`_em`; `_em_ex` empty) |
|---|---|---|---|
| Akrid | 16: 8 uAk0D (think cThinkEmAk0D), 8 uAk0E (cThinkEmAk0E), all uCtrlEnemy | same 16 | same 16 |
| VS | 1 uVsE8, no controller (pickup VS, right arm uWp41) | same | same |
| Weapon pickups | 14: 8 uWp30, 4 uWp31, 2 uWp16 | 14 + 10 = 24: adds 3 uWp15, 3 uWp31, 2 uWp33, 1 uWp19, 1 uWp1c | 14 |
| Om | — | + 1 uOm7103 at (0, -10000, 0), userData[0] = 1 | — |

- Enemy positions are identical on all three (same file). The Akrid sit between x 472…13,512, z 14,154…39,206 in 7 groups: uAk0D in groups 10 (2), 11, 12 (3), 13, 15; uAk0E in groups 22 (2) and 30 (6). Variants (`unit.kind`) 0–2.
- The easy weapons are new spots, 330–8,650 units from the nearest normal pickup (e.g. one uWp19 alone at (151, -5254, 37616), far from any normal weapon), mostly along the same path as the normal ones.
- So in LP2 the difficulty does **not** change enemy placement in 1-01 (or any chapter): Easy only adds pickups, Extreme adds nothing. Enemy strength per difficulty must come from elsewhere (parameters / code), not from OSF.
- The other 1-01 sets: `_event` = scripted scene units (6 uHmDa soldiers with uWp30, 2 uVsCB, 1 uAk66, 1 uOm8696); `_om` = 22 objects (uOm860f ×13, uOm860e ×4, uOm7100 ×3, uOm8607 ×2); `_scrset_om` = 2 uHmGenerator (not loaded by the ScrList).

## Code (addresses for the main session)

- `rObjSet` vtable `0x0164AA5C`; slot 9 `0x00FD9300` = load: checks `OSF\0` + `0x20090728`, then calls `0x00FD8BF0` (runtime setup, not read).
- `rObjSetXml` slot 14 `0x00FD9380` = **export to OSF**. Counts used slots per array (record field mem+4 == kind), builds the unit list from mem+0x29..0x2B, writes the header, calls per-record writers, stores the slot index at file +0x110, remaps `mRiderParam`, then writes the group table from `groupNo` and `mControlData`.
- Per-record writers: `0x00FD8E50` base (all common fields), `0x00FD9080` Hm (base + arms/reserve/crossNo), `0x00FD91A0` Vs (base + 4 weapon params + rider params). Ak / Om / Wp use the base writer.
- These were read as raw bytes (no disassembler); the field copies are simple `movzx/mov` and `fld/fstp` pairs, so the mapping above is reliable.

## Confidence summary

- Confirmed by code + all 243 files: header, record sizes, group table, unit list, every field offset and its reflected name, `id` = editor slot, parent reference by `id`, riderParam remap.
- Confirmed by data: angles in degrees, `parent.objSetId` = array kind (of 92 enabled parents, 72 find a record with that `id` in that array of the same file, 19 point at an array that is empty in this file, i.e. another OSF, 1 has setNo -1), `_em_ex` empty everywhere, `_em_easy` = extra pickups only, ScrList types 12 / 25.
- Guessed / unknown: `controlStatus` values, `mSetSplit` / `mSetPS3` effect on PC, `riderParam` codes ≥ 1000, `mCrossNo`, `mUserData` per think class, group `mNumber` / `mInterval` use, ScrList type 25 = Easy only, uOm7103's role.

## Open questions (need disassembly)

1. **rScrList entry types**: where are `rScrList` entries dispatched (`rScrList` vtable `0x0164BAF4`, consumer unknown) and what are mType 12, 25 and 26 (26 appears once per chapter with `mPara1 = 1`, no file)? Is 25 gated on the difficulty setting, and is there any path that loads `_em_ex`?
2. **`0x00FD8BF0`** (called by `rObjSet::load`): how are `controlStatus`, `mSetSplit`, `mSetPS3`, `mRiderParam` ≥ 512 and the group `mNumber` / `mInterval` used at runtime? Does PC skip records with `setPS3 = 1`?
