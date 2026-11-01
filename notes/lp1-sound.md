# LP1 stage sound in LP2 (Echo, 2026-11-01)

## Short answer

- **Now playing in our LP1 stages (tested in game):** LP1's own music and LP1's ambience loops.
  - s104: music. Loopback recording of the game audio: -60 dB without our table, -45 dB with it.
  - s102: ambience only -47 dB, with the 10 s repeat of our baked loop showing in the levels. Music + ambience -38 dB. Every file loads `ok` in `LPC.log`.
- **Staged for all 37 stages:**
  - `lpc\<stage>\sound\` (142 MB in total).
  - `lpc\redirect_sound_<stage>.txt`, loaded after the stage's table. `stages.txt` now appends it, so F11/Warp picks it up.
- **Data only:** no DLL change, nothing in Capcom files, and nothing in LP2's script list. It is all redirects of 1-08's own sound resources.
- **Not yet:**
  - positional SEs from seg zones (water, insects, avalanche…)
  - reverb zones and LP1 volume/reverb curves
  - effect-attached sounds (EF_* on scenery effects; these come with the effects converter)
  - surface (footstep) banks: LP2's own banks still play
- **What Chris should listen for:**
  - On spawn in most stages: LP1's wind/ambience bed, looping with no gap or pulse.
  - In the stages listed under "autostart" below: LP1's music fading in over 1.5 s.
  - In the others, music starts when you walk into LP1's music zone, as in LP1.
  - s104: the music level should change as you move between its zones (LP1 level-change requests). That part is untested.

## How it works

LP2's area loader (`0x0087E290`, per load of aArea_1_08) requests these by name, so a redirect line each is enough:

| 1-08 resource | Ours | What it does |
|---|---|---|
| `rSoundStreamRequest Sound\bgm\aArea_1_08\aArea_1_08` (STRQ) | `lpc\<stage>\sound\bgm` | The loader calls requests 0, 2 and 3 on every load. Ours: request 2 stops LP1 music left from a warp (stop by group 'L1', from any stream request). In stages where no seg zone starts music, it also chains to the first LP1 track's start. 0 and 3 have no section, so they do nothing. 1-08's FSM "BGM Request" numbers find nothing either, so LP2 prologue music can't start. |
| `rSoundSeGenerator Sound\seg\SE\aArea_1_08_se` (SEG) | `lpc\<stage>\sound\se` | LP1 ambience zones become SE zones that start our ambience request |
| `rSoundSeGenerator Sound\seg\BGM\aArea_1_08_bgm` (SEG) | `lpc\<stage>\sound\bgm` (.seg) | LP1 music zones: start / fade out / level change |
| (identity lines) `rSoundRequest lpc\<stage>\sound\amb`, `rSoundPackage lpc\<stage>\sound\SEQ_BGS_xxxx` | | so the loads use flag 0x01 and show up in the log |

Music files are LP1's Ogg Vorbis, copied unchanged as `.sngw`: 48 kHz, 2 channels (4 tracks have 6), with LoopStart/LoopEnd comments. LP2's `rSoundSourceMusic` is Ogg-only and reads the same thing. The STRQ stream table carries LP1's loop points.

### LP1 ambience (BGS)

Each stage's bed is `soundN\SE\EF\SEQ_BGS_xxxx`:
- a package of 2-4 non-looping mono waves, 10-36 s each, with fades at both ends;
- played by `soundN\seq\SEQ_BGS_xxxx`, bytecode `c1 00 c6 c2 (c5 n)… c7 cf`.

**The c5 bytes are waits in 1/30 s.** Their sum is the restart period, 8-35 s, always 0.7-2 s shorter than the wave, so consecutive copies cross-fade.

We bake that steady state into one loop:
1. Decode FWSE.
2. Mix the package's waves (power-preserving).
3. Overlap-add a copy every P samples (P rounded to 128).
4. Encode MS-ADPCM mono.
5. Write an LP2 SPAC with one wave looping 0..P-1.

The loop seams are as smooth as the surrounding samples (checked). LP2's SE waves are all mono MS-ADPCM, so LP1's stereo-ish layers are mixed down.

### Seg zones

LP1 `rSoundSeg` (XFS) and LP2 `rSoundSeGenerator` (binary) are the same design: shape, 4 corners, height, CHECK, SUCCESS bits. LP2's own stream zones even use LP1's CHECK value (c0000010). Corners, height and CHECK are copied as they are.

Nearly every stage's spawn lies inside its ambience zone (checked for all 37), so the bed starts at once. The exceptions:
- s123, s124, s141, s222, s223, s224, s411, s603: no ambience zone at the spawn;
- s222, s223, s224, s411: no ambience in LP1's data at all.

### Mapping found on the way

| LP1 value | Meaning |
|---|---|
| seg `SUCCESS` | 1 SE, 2 stream, 4 sequence, 8 reverb, 0x80 curves |
| `SUCCESS STREAM FILE NO` | BGM number + 1. Global: BGM00002 = 3, BGM00053 = 54 |
| stream zone `TEMP2` | 0 start (TEMP1 = fade-in frames), 1 fade out and stop over TEMP1 frames, 2 LP1 request TEMP1 (a level change); TEMP0 = a copy of that request's level word |
| `SUCCESS SEQ REQUEST SEQ FILE NO` | a global sequence table, solved from the single-sequence stages: 1040 = 1, 1110 = 2, 1220 = 3, 1020 = 4 … 6210 = 24 |
| `… FILE ID` | (LP1 class id << 32) \| a 32-bit name hash (hash not identified; not needed) |

LP1 STRQ v16 has 0xA0-byte sections: +0 request number (the high half is garbage), +4 category, +8 command (1 play, 7 level), +0x16 group, +0x26 level 0..127, +0x64 time in ms. LP1 request r of track k becomes our request 1000·(k+1)+r. A zone fade-out over n s becomes 1000·(k+1)+900+n (LP2 command 6).

## LP2 formats decoded (all writers rebuild every LP2 file byte for byte)

| Format | Files rebuilt | Code | Layout |
|---|---|---|---|
| STRQ v22 | 151 / 151 | `work\lp1-port\lp1_sound_strq.py` | Header 0x3C; streams 0x18 (name, size, samples, channels, loop start/end); sections 0xA8 (+0 req, +4 category, +8 command, +0x14 stop/match mode, +0x16/+0x18/+0x1A group ids, +0x24 chained request, +0x28/+0x30/+0x34 levels in dB, +0x68 fade ms, +0x98 stream); align 16; A/B/C tables; strings. Commands: 1 play, 5 play with fade-in, 10 play paused, 2 stop, 6 fade out + stop, 7 set levels, 8 scale levels (0x00579E30) |
| SPAC v10 | 259 / 259 | `lp1_sound_fmt.py` | Header 0x20; per wave a RIFF header without samples (fmt 50 bytes MS-ADPCM mono, data size, smpl 60 bytes with one loop); programs 0x14; splits 0x2C; sample pool in wave order |
| SREQ v18 | 239 / 239 | `lp1_sound_fmt.py` | Header 0x34; requests 0xA0 (+0x90 package index into a path table); path table; strings aligned 16; A/B/C |
| SEG v8 | 335 / 335 | `lp1_sound_fmt.py` | 'SEG\0' v8, records 0x2C0 (field map in the module), boxes 0x30. Record layout from 0x00FE7A00; resource paths are 64-byte strings, "NONE" = none |
| LP1 FWSE | | `lp1_sound_fmt.fwse_decode` | MT Framework IMA: high nibble first, delta = step·(2n-15), 18-bit history, output >> 4, symmetric index table. 0x400-byte header |
| MS-ADPCM | | `lp1_sound_fmt.msadpcm_encode` | 7 standard coefficients, best per block; 36 dB SNR on LP1 ambience |

## Tools

- `python work\lp1-port\lp1_sound.py [stage ...] [--force]`: all 37 by default. It takes about 80 s in total and is resumable (manifest newer than tools and archive → skip). It stops before the next stage if `work\STOP` exists. Progress is in `work\scratch\echo\sound_progress.json`.
- `lp1_sound_amb.py`: ambience and seg zones.
- `python work\lp1-port\lp1_sound_fmt.py`: format self-test.
- `lp1_sound_inv.py`: inventory of the LP1 sound files.
- Per-stage report: `lpc\<stage>\sound\manifest_sound.json`.
- Audio check without ears: `work\scratch\echo\loopback\loopback.exe <s> <wav>` records what the PC plays (WASAPI loopback); `rms.py` prints a level per second.

## Per stage

Autostart = the music request 2 starts at spawn. Zones = converted ambience / music zones. Columns: stage, autostart, tracks, ambience loop (period), amb zones, music zones, LP1 zones not converted.

| Stage | Autostart | Tracks | Ambience (period) | Amb | Mus | Not converted |
|---|---|---|---|---|---|---|
| s102 | BGM00022 | BGM00022 | SEQ_BGS_1020 10.0s | 1 | 0 | reverb 2, curves 2 |
| s104 | BGM00002 | BGM00002, BGM00005 | SEQ_BGS_1040 16.33s | 4 | 9 | reverb 6, curves 5, SE 2 |
| s105 | BGM00042 | BGM00042 | SEQ_BGS_1050 9.0s | 1 | 0 | reverb 2, curves 2 |
| s106 | - | BGM00043, BGM00024 | SEQ_BGS_1060 9.0s | 1 | 1 | - |
| s111 | - | BGM00008, BGM00020 | SEQ_BGS_1110 11.57s | 1 | 2 | reverb 2, curves 1, SE 9 |
| s112 | BGM00030 | BGM00030 | SEQ_BGS_1110 11.57s | 1 | 0 | - |
| s113 | - | BGM00003, BGM00009 | SEQ_BGS_1110 11.57s | 1 | 2 | reverb 1, curves 1 |
| s121 | BGM00023 | BGM00023 | SEQ_BGS_1210 9.9s | 1 | 0 | reverb 4, curves 4 |
| s123 | BGM00011 | BGM00011 | - | 0 | 0 | - |
| s124 | BGM00010 | BGM00010, BGM00033 | SEQ_BGS_1220 35.27s | 1 | 0 | reverb 3, curves 3 |
| s131 | - | BGM00032, 40, 41, 44 | SEQ_BGS_1310 8.0s | 1 | 1 | - |
| s132 | - | BGM00034, BGM00044 | SEQ_BGS_1310 8.0s | 1 | 2 | reverb 6, curves 6 |
| s141 | BGM00015 | BGM00015, BGM00016 | SEQ_BGS_1410 8.0s, 1411 9.0s | 4 | 0 | SE 2, reverb 11, curves 11 |
| s151 | BGM00044 | BGM00044 | SEQ_BGS_1310 8.0s | 1 | 0 | - |
| s201 | BGM00045 | BGM00045 | SEQ_BGS_2010 8.0s | 1 | 0 | - |
| s202 | BGM00046 | BGM00046 | SEQ_BGS_2020 9.0s | 1 | 0 | reverb 2, curves 1 |
| s204 | - | BGM00014, 46, 47 | SEQ_BGS_2040 8.0s, 2020 9.0s | 2 | 3 | reverb 7, curves 7 |
| s205 | BGM00013 | BGM00013, BGM00048 | SEQ_BGS_2050 8.0s | 1 | 0 | reverb 1, curves 1 |
| s211 | BGM00012 | BGM00012 | SEQ_BGS_2110 8.0s | 1 | 0 | reverb 2, curves 2 |
| s221 | - | BGM00004, BGM00035 | SEQ_BGS_1050 9.0s | 3 | 6 | SE 1, reverb 4, curves 4 |
| s222 | BGM00017 | BGM00017 | - | 0 | 0 | reverb 1, curves 1 |
| s223 | - | BGM00006, BGM00007 | - | 0 | 1 | reverb 3, curves 3 |
| s224 | BGM00017 | BGM00017, BGM00018 | - | 0 | 0 | reverb 3, curves 3 |
| s401 | - | BGM00049, 50, 51 | SEQ_BGS_4010, 4011, 4012 9.0s | 3 | 3 | reverb 10, curves 10 |
| s402 | - | BGM00052, BGM00053 | SEQ_BGS_4012 9.0s, 4020 9.5s | 3 | 3 | SE 16, reverb 2, curves 2 |
| s411 | - | BGM00031, BGM00052 (+53) | - | 0 | 3 | SE 5, reverb 5, curves 5 |
| s412 | - | BGM00029, BGM00037 | SEQ_BGS_1210 9.9s | 1 | 2 | reverb 7, curves 7 |
| s413 | - | BGM00028, 52, 53 | SEQ_BGS_4020 9.5s, 4012 9.0s | 3 | 5 | SE 5, reverb 4, curves 4 |
| s501 | - | BGM00025, BGM00053 | SEQ_BGS_4020 9.5s | 1 | 2 | SE 13, reverb 6, curves 6 |
| s502 | - | BGM00026, BGM00027 | SEQ_BGS_5020 9.97s | 1 | 1 | SE 6, reverb 4, curves 4 |
| s601 | BGM00039 | BGM00039 | SEQ_BGS_6010 8.0s | 1 | 0 | - |
| s602 | BGM00039 | BGM00039 | SEQ_BGS_6020 8.0s | 1 | 0 | - |
| s603 | - | BGM00039, 54, 55 | SEQ_BGS_6030 8.0s | 1 | 1 | - |
| s611 | - | BGM00056 | SEQ_BGS_2020 9.0s | 1 | 1 | SE 6 |
| s612 | - | BGM00057, BGM00058 | SEQ_BGS_6020 8.0s | 1 | 1 | - |
| s621 | BGM00059 | BGM00059 | SEQ_BGS_6210 8.0s | 1 | 0 | - |
| s622 | BGM00060 | BGM00060, BGM00061 | SEQ_BGS_1050 9.0s | 1 | 0 | - |

**Autostart rule (my reading, not confirmed from LP1 code):** start the first own track at spawn only when no seg zone of the stage starts a track; otherwise LP1's zones start the music. Two consequences:
- In "-" stages the music begins where LP1's start zone is. Only s111, s131, s223 and s412 have a music-start zone at the spawn.
- Some LP1 stages may start music from stage code (`cStage*`) that we don't run. If a stage is silent for too long, add its first track as autostart.

## Open / next

1. **Positional SEs** (seg SUCCESS 1, ~90 zones; most are s402/s411/s413/s501/s502 file 35, s611 file 86, s111 file 2):
   - the global LP1 SE file table, solved the same way as the sequences;
   - a full LP1 SPAC v3 → v10 converter (programs/splits keep their layout; the volumes are 0..127 integers in LP1 and dB floats in LP2);
   - SREQ v14 → v18 request mapping (0x98 → 0xA0 bytes, fields not mapped yet).
2. **Reverb zones** (SUCCESS 8, 37 stages): LP1 `rReverb` (rev_win XFS) → LP2 `SET REVERB` index into `rPlanetReverb`.
3. **In game, untested:** s104's level-change and fade zones; music-start zones (s131, s111); and warping from one LP1 stage to another. Request 2's stop should end the old track; listen for two songs at once.
4. The LP2 surface banks (MT_*) and LP2's leftover -60 dB background in 1-08 are still there; LP1's MT_* banks would come with item 1.
