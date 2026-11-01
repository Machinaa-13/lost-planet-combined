# Chris's decision: rewrite the whole thing (2026-10-30, for WC)

Chris, after the "own what we change" decision and a talk about a separate exe:

> "fuck it, lets do that actual hard thing lets rewrite the whole ass thing"

What he wants, in his own earlier words: "rewrite it so that both games can run without any issues and all you would need to do is plug in all the files from both games and you're done". In other words, a fully standalone Lost Planet Combined engine (like re3/reVC or OpenMW) that needs only the data files of each player's own LP1 and LP2, with no Capcom exe at run time.

## What Claude Code told him (so WC has the same picture)

- **Same method, new finish line.** Swap-in rebuilds with shadow verification stay the way to do it, because that's the only way to check a rewrite of this size. The game stays playable the whole time. The change is that we don't stop at "own what we change"; we keep owning systems until `LP2DX11.exe` isn't needed.
- **Scale, honestly.** Game code is ~41,000 functions / 12.3 MB. Job 04's pace (~30 small functions/hour, ~1–1.5 KB/hour for big ones) means thousands of hours in total. On top of that, a standalone exe can't use Capcom's copies of the middleware, so it needs:
  - physics to replace Havok (e.g. open-source Jolt)
  - our own UI to replace Scaleform (already planned)
  - our own renderer (the V2 item)
  - Steam networking (next)
- **Recommendation given:** keep playable milestones so the project never goes years without Chris and his friends playing:
  1. **V1 = the hybrid** (our code plus Capcom's code from each player's own copy, our own launcher): LP1 + LP2 co-op with friends.
  2. **Then keep owning systems**, tracked as a visible "% owned" number, until the exe is gone. Physics, UI and renderer are the big standalone blockers.
  3. **Write all new code as if it must stand alone** (our own data structures, clean interfaces) so nothing has to be redone later.

## Answer from Chris: extend

**Chris: "okay fine hybrid".** V1 stays the hybrid (play with friends first). After V1, keep owning systems until the game is fully standalone. Full rewrite is the long-term destination, not a replacement for V1.

## Update, same day: rewrite dropped

After hearing how the hybrid works (a launcher starts his own LP2 exe with our DLL, and our code replaces systems one by one), **Chris: "screw the rewrite, I guess WC was right"**. The plan is now **"own what we change"**, the way WC proposed it. The full standalone rewrite is no longer a goal. We keep owning systems where we need to change them (LP1 maps and cutscenes, networking, UI, camera, input) and leave the rest running as Capcom's code. Writing new code cleanly (own data structures, clean interfaces) still applies, because it's cheaper to maintain.

## Update, 2026-10-31: rewrite track (from Chris's chat with WC)

After hearing about Jolt as a Havok replacement, Chris was back on board ("oh fuck ya then"). WC put a **rewrite track** into the design doc:
- It runs in the background, next to the feature work.
- **Once Steam co-op works, one measured overnight run decides** whether to go all the way: native 64-bit, the new renderer, **Jolt instead of Havok**, and our own UI instead of Scaleform.
- V1 stays hybrid until then.

**Facts from job 05 that WC asked to confirm** (`lp1-map-test.md` §10, `lp1-map-test-job05-A.md`):
- **Walking does not use Havok.** The character controller is `cScrAdj` (`uCharacter` +0xE00), and it queries only LP2's own SBC collision (`sCollision`). Characters just push their own Havok body into the world, so physics objects bump into them.
- **Havok handles:** projectiles like grenades (`uShell01`: `hkpRigidBody` at +0xB50, no SBC fallback), ragdolls, debris and props. All of these collide only with the area Havok world from ScrList mType 15.
- **Not yet checked:** how Vital Suits move. Havok vehicle classes exist in the exe; whether VS locomotion uses them or `cScrAdj` is a question for the rewrite-track sizing.
- So a Jolt swap is contained (projectiles, ragdolls, debris, props, maybe VS), not core character movement.

**Job 06 as WC described it to Chris** (prompt not written yet):
- Steam networking (main track)
- mouse and camera feel: raw input, blur off, the turn shake, the quick-turn fix, the reticle setting
- the 4 GB memory flag check
- more LP1 stages (side track)
- the start of the rewrite track

## What this changes right now

Nothing in job 05: the SBC/MOD writers and the Steamworks plan are needed on either path. Possible additions for WC to schedule:
- a "% owned" metric in `work\rebuild\tracker.csv`, covering all game functions and not just the camera scope
- an early look at Havok usage (how much physics LP2 really uses) to size a Jolt replacement
- the launcher exe (small; useful on either path)
