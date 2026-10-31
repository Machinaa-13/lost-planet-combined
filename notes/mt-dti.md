# MT Framework type registration (MtDTI) in LP2

Date: 2026-10-30. Program: `LP2DX11.exe.unpacked.exe`. Scripts: `work\ghidra-scripts\ScanDTI.java`, `work\py\dti_names.py`.

## Short version

Every MT class has one static **MtDTI** object ("data type info") in `.data`. A compiler-generated static initializer builds it at startup.
The DTI holds the class name, parent, object size and a 31-bit type ID. A per-class DTI vtable can create an instance.
Every class vtable has `getDTI()` at **slot 4**, which returns that static object. So name string → DTI → `getDTI` → class vtable → all virtual functions.

Result: **3,545 classes**, 3,527 with a class vtable (3,502 high confidence), 22,348 functions and 10,514 labels named in the Ghidra project.

## The static initializer (one per class)

All of them sit in `0x012FC000`–`0x01345000` and are listed in the CRT initializer table:

```
push <flag>            ; 0 normal, 1 abstract, 2 ?
push <type id>         ; 0 = compute CRC32(name); otherwise an explicit ID (e.g. uCtrlCamera = 0x10100000)
push <object size>     ; sizeof(class), e.g. sCamera = 0xD50
push <parent DTI>      ; address of parent's static DTI
push "<class name>"
mov  ecx, <static DTI> ; e.g. sCamera::DTI = 0x018E1710
call 0x0078F840        ; MtDTI::MtDTI(name, parent, size, id, flag)
push <atexit thunk>
mov  [static DTI], <per-class DTI vtable>   ; turns the base MtDTI into "sCamera::MyDTI"
call 0x012244B1        ; atexit
```

## MtDTI layout (32-bit)

| Offset | Field | Notes |
|---|---|---|
| +00 | vtable | base `0x016DF930`; replaced by the per-class `MyDTI` vtable |
| +04 | `const char* name` | |
| +08 | next sibling | children of one parent form a linked list |
| +0C | first child | |
| +10 | parent DTI | null parent → root at `0x018503B4` |
| +14 | hash-chain next | 256-bucket table at `0x018D1F28`, indexed by `id & 0xFF` |
| +18 | object size (low 24 bits) | |
| +1B | flag byte | 1 = abstract (89 classes), 2 = 25 classes (mostly filters/`uSynchro*`), 0 = rest |
| +1C | type ID | `CRC32(name) & 0x7FFFFFFF` when the init passes 0 (1,694 classes); explicit otherwise (1,851) |

- Hash at `0x00791410`: table-driven CRC-32, standard table at `0x016C2318` (`00000000 77073096 ee0e612c…`), initial value `0xFFFFFFFF`, no final XOR.
- The ctor links the DTI under its parent and into the hash table, so at runtime the game can find any class by name or ID. That's how resources and objects are created from type IDs in files.
- Root: `0x018503B4` is the hidden root. `MtObject`'s own DTI is `0x018EA454`.

## Per-class DTI vtable (`<Class>::MyDTI::vftable`)

| Slot | What |
|---|---|
| 0 | MyDTI destructor |
| 1 | `newInstance()`: allocates `size` bytes, alignment 0x10, through the allocator at `[0x0184FBD8]` (vtable +0x14), then calls or jumps to the class ctor with `ecx = new block` |

Abstract classes keep the base vtable `0x016DF930`, whose `newInstance` (`0x004A5540`) returns null.

## Class vtables

- `getDTI()` is `mov eax, <static DTI>; ret` (6 bytes) and sits at **slot 4** in 3,526 of 3,527 vtables.
- MtObject has 5 slots: `[0]` scalar deleting dtor, `[1]`–`[2]` base virtuals, `[3]` **createProperty(MtPropertyList\*)** (registers every reflected field; see `notes\structure.md`), `[4]` getDTI.
- The cArea family has a second DTI-returning virtual at slot 9 (cArea returns its own DTI, aEpisodeBase returns `&aGame::DTI`). The scan now requires getDTI at slot 4. `cSystem` (base of all `s*` managers) has 8, `cUnit` (base of all `u*` objects) 13.
- `u*` game objects have big vtables: uCharacter 91, uCharacterBase 333, uFighter 427, uVitalSuit 755 slots.
- How a class's vtable is found: locate the table that holds that class's `getDTI`. When several do (subclasses without their own DTI inherit `getDTI`), pick the one the class ctor stores (837 confirmed this way). Otherwise pick the one with the most code references, because base vtables get re-stored by every descendant's inlined ctor and dtor (25 classes, medium confidence).
- `_purecall` is `0x01224E1D`. Abstract classes have it in their pure slots.

## How the names were made

- `<Class>::DTI`, `<Class>::vftable`, `<Class>::MyDTI::vftable`: labels.
- `<Class>::MyDTI::newInstance`, `<Class>::<Class>` (ctor, from newInstance), `<Class>::getDTI`, `<Class>::dtor` (slot 0).
- `<Class>::vfunc_NN` (NN = slot index, decimal): named after the class that **introduces** the function at that slot, walking up the hierarchy while the parent has the same function at the same slot.
- A function used by unrelated classes gets the lowest common ancestor: `<LCA>::vfunc_NN`, or `<LCA>::shared_<addr>` if the slots differ (1,862 such). Tiny (≤ 8 bytes) stubs shared at the MtObject level are left unnamed.
- Only Ghidra default names (`FUN_…`) were replaced. Every applied name has an `LPC MT DTI` bookmark with confidence and evidence.

Vtable lengths are approximate: the scan reads pointers until the next vtable start or a code-referenced slot.
Parents are tightened so they're never longer than their shortest child, but never below the last slot a child inherits unchanged. Leaf vtables may still overrun by a few slots into a neighbour that nothing references.

## Hierarchy facts (from `work\function-map\dti_classes.csv`)

- 371 direct children of MtObject. Depth goes to 15 (`u*` characters and VS).
- Prefixes: `c` 1,468, `u` 1,319, `a` 277, `r` 268, `s` 145, `Mt` 43, `n` 20 (namespaces like `nDraw::`).
- `a*` = scene/flow layer: `aLost2`, `aMenu`, `aFlow`, `aGame`, `aLobby`, `aEpisodeBase` → `aEpisode_1…6`, `aEpisode_TUTOREAL`, `_ONLINE`, `_BLOODY`, and `aAreaEpisodeBase` with 212 children (the per-chapter areas).
- Biggest families: `cThinkNetPuppetVS` 133, `cThinkOm86xx` 130, `cResource` 111, `uOm86XX` 94, `uPlanetFlash` 66 (every Flash screen `uId*`).

## Gaps

- 18 classes have no vtable (abstract helpers with no `getDTI` in any table, e.g. `nDraw::Resource`, `MtGeometry`, some `cThinkNet*`).
- `aEpisodeBase` and `aGame` resolve to the same vtable (`0x013855C8`). One of them is wrong; check by hand.
- Classes with an explicit type ID: the ID looks structured (`0xCCSS....`). Worth decoding later; it's probably how XFS/ARC files refer to classes.
