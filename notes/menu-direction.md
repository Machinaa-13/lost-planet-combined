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

**Chris's follow-up:**
- **The logo can stay**, at its correct aspect ratio rather than stretched into side panels.
- **The title video swaps between LP1's and LP2's**, which matches the "main menu scene follows the campaign you're continuing" decision.
- **No "press start" title screen (Chris, 2026-10-30):**
  - The game opens straight into the main menu, with the video background and logo behind it.
  - There's no "PRESS ENTER" step; the "PRESS ENTER" line in the mockups is replaced by the menu itself.
  - Like Halo 3.
- **Approved layout (Chris: "okay I like that"):** `work\scratch\mock\menu_lp1_snow.png` / `menu_lp2.png`, made with `compose_menu.ps1`. It's a layout sketch; WC's mockup gives the final look.
  - background video at full width
  - logo top left, with the menu list under it: **Campaign, Versus, Settings, Quit**
  - **one Campaign item (Chris):** the host switches between Lost Planet and Lost Planet 2 in the lobby (`< LOST PLANET >`, with stage and difficulty), not in the main menu. The background video follows that choice.
  - selected item in orange, with a "Continue: <stage> – <difficulty>" line under the list
  - party roster (Steam lobby) top right, with an invite slot
  - key hints bottom left
- **Logo:** smaller, **top left** of the screen (Chris changed it from right to left), with the orange accent line under it and the menu list below it (from the mockups in `work\scratch\mock\`, made from real title-video frames with `utils\mfgrab`).
- **Fill rule:** "if it doesn't fit then we blur". A video that matches the screen's aspect plays as is. Otherwise it plays centered at its own aspect, with blurred, stretched copies of itself filling the sides. No crop, no stretch.

LP1's title videos are in the LP1 install: `nativePC\movie\titlemenu1.wmv` (134 MB), `titlemenu2.wmv` (181 MB), `titlemenu3.wmv` (145 MB), and `demoloop.wmv` (52 MB). They're the same WMV container as LP2's `title_bg_ep01.wmv`, so LP2's player should take them. Movies may be opened by file path rather than `getResource`; if so, the redirect goes in the file-open hook (`files.cpp`).

**Suggested placement:** after the Steamworks seam works with LP2's existing menus. The Halo-style hub becomes the front end of our launcher/menu work.
