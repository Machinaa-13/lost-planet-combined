# Menu direction (Chris, 2026-10-30, for WC)

Chris shared two videos as inspiration for our menus: the Halo 3 main menu and the Halo Reach main menu. **He leans towards Halo 3's design, and likes Reach's features.**

What that means for Lost Planet Combined (Claude Code's reading, from what these menus are known for; nothing is copied from them):

**Halo 3's look**
- a slow camera pan across a live 3D scene behind the menu (for us: an LP1 or LP2 location, e.g. snowfield or E.D.N. III jungle)
- one clean, left-aligned list of top-level choices
- the party roster always visible on the right

**Reach's features**
- your own character standing in the scene (for us: your LP1 or LP2 soldier, in your chosen loadout/colors)
- roster entries with per-player details (name, rank/level, ready state, voice)
- network mode as one lobby setting: Online (Steam) / System Link (LAN) / Local
- the lobby is the hub: friends join your party at the main menu, then the host picks **LP1 Campaign**, **LP2 Campaign** or **Versus**, and the whole party goes in together

**Why it fits:**
- This maps directly onto a Steam lobby (track C, `steamworks-plan.md`).
- It also fits the 16-member session the engine already supports.
- It needs our own UI layer instead of Scaleform: the planned Scaleform replacement. LP2's Flash menus stay in place until then.

**Title screen (Chris, 2026-10-30 evening):** keep LP2's existing title background video (`nativePC\movie\title_bg_ep01.wmv`, 98 MB), but:
- full width at 32:9
- without the video filter on top (to be identified; possibly a Flash overlay, or the effect particles `effect\efc_tex\ls00xx` that the title loads)
- without the side panels showing the Lost Planet 2 logo (texture `flash\surround\SSBG_ID`, requested at start-up)

The video is 16:9. Options for 32:9: zoom-crop to fill the width, blurred extended edges, or black sides. To decide with Chris.

**Suggested placement:** after the Steamworks seam works with LP2's existing menus. The Halo-style hub becomes the front end of our launcher/menu work.
