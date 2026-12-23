// Construct (Forge1, 2026-12-08): our in-game map editing mode. Fly a free camera, place / move / rotate / delete
// objects, weapons, Vital Suits, player spawns and enemy spawners on the loaded map, save the layout as a data file
// (nativePC\lpc\construct\<map>.json), and switch between editing and playing it. Design + how-to: notes\construct.md.
// Off unless LPC.ini [Construct] Enabled=1. Every change is an Edit message (add / set / del), so co-op editing can
// later send the same messages to the host (host authority) and get them back.
// The logic, input and door live in dev\construct.cpp; the drawing (markers, bars, library) in ui\ui_construct.cpp,
// through our UI's theme tokens and skin.
#pragma once
#include <string>
#include <vector>

void ConstructInstall();         // main.cpp, after SpawnInstall
bool ConstructEnabled();         // [Construct] Enabled=1
// game thread, start of the sPlanetArea update (dev\warp.cpp hkAreaMove): queued input actions, cursor ray, resync
void ConstructFrame();

// ---- overlay.cpp (DirectInput hooks / Present thread)
bool ConstructBakeTables();     // Forge8: a play-test bake's reload is under way (warp.cpp keeps its nav table)
bool ConstructCapturing();       // edit mode: the game gets no keyboard / mouse; Construct reads them
// raw device state (dev 1 mouse: DIMOUSESTATE(2), dev 2 keyboard: 256 DIK bytes); zeroes the toggle key for the game
void ConstructDeviceState(int dev, void* data, unsigned size);
bool ConstructPadState(void* xinputGamepad);   // Forge4: pad 0's XINPUT_GAMEPAD each read (ui_input.cpp); true = blank it for the game
void ConstructPadFake(unsigned buttons, int lx, int ly, int rx, int ry, int lt, int rt, double seconds);   // door tests
void ConstructPresent();         // every Present (camera flight, key edges), before the UI frame
bool ConstructOverlayWanted();   // something to draw this frame
void ConstructUiDraw();          // ui\ui_construct.cpp, inside the overlay's ImGui frame
void ConstructPanel();           // F11 overlay section (debug readout)

// ---- what the UI draws (Present thread)
enum ConstructType { kConSpawn, kConWeapon, kConVs, kConObject, kConSpawner, kConPiece, kConZone, kConTeleport, kConPrefab,
                     kConLight, kConEffect, kConSound, kConTypes };   // Forge8: lights, effects, sound emitters   // Forge6: prefabs (palette only)   // Forge4: zones, teleporters
struct ConstructItemView {
    unsigned id; int type; std::string cls; float pos[3]; float yaw; bool live, failed, locked; std::string label; float size[3] = {};
    int team = 0, order = 0, ammo = 0, count = 1; float respawn = 0;   // Forge3: the item's settings (properties panel)
    bool occluded = false;                                            // Forge3: its marker is behind a wall / piece
    bool soft = false; int channel = 1;                               // Forge4: kill zones (size = the box), teleporters
    float pitch = 0, roll = 0;                                        // Forge5: building blocks' tilt (degrees)
    bool selected = false;                                            // Forge6: in the selection
    float rate = 50.f;                                                // Forge6: heat / cold zones: T-ENG per second
    int modes = 0;                                                    // Forge7: gametype labels (bit per ConstructMode; 0 = every mode)
    bool outMode = false;                                             // Forge7: not in the mode the play-test previews (drawn faint)
    int colour = 0; float bright = 1.f, range = 1000.f;               // Forge8: lights: colour preset, brightness, reach (cm)
    int request = 0;                                                  // Forge8: sound emitters: the bank's request number
};
// Forge7: gametype labels for later Versus (LP2's Versus modes): an item can be limited to some of them; the map's
// "PLAY-TEST AS" setting previews one (items not labelled for it stay out of the play-test)
enum ConstructMode { kModeElim, kModeTeam, kModePost, kModeEgg, kModeFugitive, kModeCount };
const char* ConstructModeLabel(int mode);   // "Elimination", ...
std::string ConstructModesText(int mask);   // "every mode", "Post Grab", "team modes", ...
constexpr unsigned kConstructMapId = 0xFFFFFF00u;   // Forge7: the properties panel shows the map's settings (M, E on nothing)
// Forge3: the properties panel's fields (ConstructSetProp)
enum ConstructProp { kPropTeam = 1, kPropOrder, kPropRespawn, kPropAmmo, kPropCount, kPropType, kPropLock, kPropYaw,
                     kPropWidth, kPropDepth, kPropHeight, kPropSoft, kPropChannel,   // Forge4: zones, teleporters
                     kPropX, kPropY, kPropZ, kPropPitch, kPropRoll, kPropResetRot, kPropSnapNow,   // Forge5: exact coordinates
                     kPropRate, kPropFloor,   // Forge6: heat / cold zones' T-ENG per second, drop to the floor
                     kPropModes,              // Forge7: gametype labels (mask)
                     kPropMapSpeed, kPropMapGravity, kPropMapWeather, kPropMapFog, kPropMapPreview,   // Forge7: map settings
                     kPropMapLoad, kPropMapAutoSave,   // Forge8: load the saved layout (pad), auto-save minutes
                     kPropMapLeave,                    // Forge8 (ForgeCheck 27): leave Construct (back to normal play)
                     kPropColour, kPropBright, kPropRange, kPropRequest,   // Forge8: lights, sound emitters
                     kPropLast };
struct ConstructPalView { int type; std::string cls, label; float size[3] = {}; };   // size: building blocks (cm)
struct ConstructView {
    int mode = 0;                // 0 off, 1 edit, 2 play
    std::vector<ConstructItemView> items;
    bool hit = false;
    float place[3] = {}, eye[3] = {}, fwd[3] = {0, 0, 1}, dist = 0;
    unsigned hover = 0, grab = 0;
    float ghost[3] = {}, ghostYaw = 0;
    float ghostPitch = 0, ghostRoll = 0;   // Forge5: the held piece's tilt
    bool nudgeWorld = false;     // Forge5: arrows move along the world axes (N)
    int selCount = 0;            // Forge6: items selected
    bool boxing = false;         // Forge6: box select waiting for its second corner (from boxA to the cursor)
    float boxA[3] = {};
    std::vector<ConstructItemView> ghosts;   // Forge6: where the carried group / the prefab about to be placed lands
    float placeYaw = 0;          // Forge3: the yaw a click places with (magnets included)
    bool magnet = false;         // Forge3: the placement / held piece is snapped to another piece
    bool pad = false;            // Forge4: the last input came from the controller (pad hints)
    std::string map, toast;
    double toastAge = 1e9;       // seconds since the last message
    float grid = 0, rot = 0, hold = 0;
    bool free = false, dirty = false, noSnap = false;
    int pal = 0;
    std::vector<ConstructPalView> palette;
    int undo = 0, redo = 0, maxItems = 0, maxVs = 0, maxSpawners = 0, maxPieces = 0, keyVk = 0;
    int liveUnits = 0;           // Forge4: game units this layout has in the world now (VS, weapons, objects, enemies)
    int bake = 0;                // Forge3: 0 idle, 1 building the nav, 2 reloading the area with it
    double bakeSeconds = 0;      // since the bake started
    int bakePieces = 0;
    std::string bakeErr;         // the last bake's failure ("" = fine)
    std::string nav;             // Forge3, the status panel: "up to date", "rebuilt on play", "no blocks", "not this map", "off"
    // Forge7: map settings (saved with the layout): game speed % (play-test), physics gravity %, weather / fog drawn,
    // the gametype the play-test previews (-1 = everything)
    int mapSpeed = 100, mapGravity = 100, mapPreview = -1;
    bool mapWeather = true, mapFog = true;
    // Forge8: a question before a load / save replaces something ("" = none; lines split by \n), its two answers
    std::string ask, askYes, askNo, askTitle;
    int autoSaveMin = 3;                  // Forge8: auto-save every n minutes (0 = off)
    int kept = 0;                         // Forge8: items the last load left out (kept in the file)
    int maxLights = 0;                    // Forge8
    std::vector<int> reqNums;             // Forge8: the properties panel's sound emitter: its bank's request numbers
    std::vector<char> req3d;              //   and whether each is positional (1) or heard everywhere (0)
};
void ConstructSetAutoSave(int minutes);   // Forge8: our menus (also writes LPC.ini [Construct] AutoSaveMinutes)
int ConstructAutoSaveMinutes();
const char* ConstructFxColourName(int k);   // Forge8 (dev\construct_fx.cpp): a light's colour preset
int ConstructFxColourCount();
void ConstructGetView(ConstructView* v);
const char* ConstructTypeLabel(int type);   // "Player spawns", "Weapons", ...

// the library (palette) panel: open / closed and its input live on the Present thread
struct ConstructLibInput { float mx = 0, my = 0; bool click = false; int wheel = 0; bool up = false, down = false, left = false, right = false, enter = false, back = false, backspace = false; std::string typed;
                           int field = 0;      // Forge5: the settings row to select (door props <id> <field> ...; 0 = none)
                           bool del = false, rename = false; };   // Forge7: the library's prefab rows (Delete / F2; pad Y / Start)
bool ConstructLibraryOpen();
bool ConstructHelpOpen();   // Forge8: the help panel with every key (H / pad Back)
void ConstructLibraryTake(ConstructLibInput* in);   // this frame's input (consumed)
void ConstructLibraryClose();
void ConstructPick(int palIndex);                   // select a palette entry (queued to the game thread)
// Forge7: the name field (Ctrl+G / LB+Y: save the selection as a prefab under a name; F2 / Start on a prefab: rename)
int ConstructNameOpen();                            // 0 closed, 1 save, 2 rename
std::string ConstructNameInitial();                 // the text it opens with (the next "Prefab N", or the old name)
std::string ConstructNameOld();                     // rename: the prefab's name now
void ConstructNameTake(ConstructLibInput* in);      // this frame's input (consumed)
void ConstructNameDone(const std::string& text);    // Enter: queued to the game thread (one undo step)
void ConstructNameCancel();
void ConstructPrefabRename(const std::string& name);   // opens the name field for this prefab
void ConstructPrefabDelete(const std::string& name);   // after the library's confirm; Ctrl+Z brings it back
void ConstructUndo(bool redo);

// Forge3: the properties panel (E on an item in edit mode): its input lives on the Present thread like the library's
bool ConstructPropsOpen();
unsigned ConstructPropsItem();                      // the item it shows (0 = closed)
void ConstructPropsTake(ConstructLibInput* in);     // this frame's input (consumed)
void ConstructPropsClose();
void ConstructSetProp(unsigned id, int field, float value);   // queued to the game thread (one undoable edit)

namespace door { struct Json; Json ConstructCommand(const std::vector<std::string>& args, const std::string& agent); }
