# Credits

Lost Planet Combined is a private fan project. These people's work is part of it.

## Flawed Oberron

- **[lp2-mapedit](https://github.com/FlawedOberron/lp2-mapedit)** (MIT). `lp1-port/lp1_mopp.py` adapts his Havok packfile reader and his MOPP writer / reader. They build the physics floor for every converted LP1 stage. `lp1-port/lp1_lightocc.py` follows his approach to light baking (an idea, no code).
- **[xlive-steamworks-lp2](https://github.com/FlawedOberron/xlive-steamworks-lp2)** (MIT), which is built on sokie's [xlive-steamworks](https://github.com/sokie/xlive-steamworks). `dll/src/dev/netlog.cpp` and our `xlive.dll` net log are adapted from his `gamelog.cpp`. Our crash report's address-space check and our AI aim-lead research follow his ideas.

Thank you.

## Libraries and tools

- **MinHook** by Tsuda Kageyu, BSD 2-clause (`dll/third_party/minhook`). Compiled into our DLL.
- **Dear ImGui** by Omar Cornut, MIT (`dll/third_party/imgui`). The F11 developer overlay.
- **Steamless** by atom0s, CC BY-NC-ND 4.0. Bundled unmodified in the tester kit to unwrap each player's own exe.
- **Python**, **numpy** and **Pillow**. Bundled in the tester kit for the converters.

Details: `notes/third-party.md` (outside this repo) and each kit's `LICENSES/` folder.

Lost Planet and Lost Planet 2 are Capcom's. This repository holds none of their files. Every player builds the game content from their own copies.
