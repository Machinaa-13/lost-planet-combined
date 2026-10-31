# Pace log: estimate vs actual (for WC's timeline)

Chris asked to see how estimates hold up. Times are wall-clock from go-ahead to working in game, including the in-game fixes. Job 05, 2026-10-30.

| Work | Estimate given | Actual | Who |
|---|---|---|---|
| SBC collision writer + walkable s112 | 1–2 weeks | ~2.5 h (converter ~1 h; walk table fixed after one crash) | Permafrost |
| MOD scenery writer + visible s112 | 2–4 weeks | ~2 h (lightmap UV bug fixed in ~3 min after Chris spotted it) | Whiteout |
| Havok floor for grenades (generated HKX) | (MOPP route 3–5 days) | ~10 min | Permafrost |
| Partner AI nav mesh (LNV generator) | 2–3 days | ~25 min | Permafrost |
| Sky/fog/lighting (env schedulers) | not estimated | ~13 min | Whiteout |
| Steamworks seam *plan* (no code) | n/a | ~1 h | main session |
| Dev tools (fly, speed) | n/a | ~10 min | main session |

**What this says:**
- Format work goes much faster than estimated. Each one is decode, then a byte-identical round trip, then a writer, with teammates in parallel. The estimates were human-paced.
- **Rule from now on:** estimate format/converter work in hours to a day, not weeks.
- What stays slow:
  - in-game verification that needs Chris (play sessions)
  - multi-player testing (needs real friends on real PCs)
  - big branchy code rebuilds (~1–1.5 KB/h, `rebuild-loop.md`)
- Still estimated in weeks, and to be checked here when done:
  - the other 36 LP1 stages (Whiteout said 2–3 weeks)
  - Steam co-op (5–8 weeks; mostly testing)
