// Construct building blocks (Forge2, 2026-12-08): pieces from work\lp1-port\construct_kit.py placed at run time with LP2's
// own object-collision path (walk + bullet) and a world-space model on a runtime scenery uScr. notes\construct.md.
// Game thread only (the Construct safe point / door jobs).
#pragma once
#include <string>
#include <vector>
#include "../liveunit.h"

struct KitPieceInfo {
    std::string name, kind, label;   // "ramp", "concrete", "Ramp to 1 m"
    std::string style;               // Forge10: its default surface style (an id of KitStyles(); "" = no object look)
    float size[3] = {};              // cm (x width, y height, z depth), footprint centred on the origin
};

struct KitPlaced {
    int col = -1;                    // sCollision entry id (valid in the area instance it was made in)
    unsigned exits = 0;              // AreaExitCount() when it was made
    LiveUnit scr;                    // the uScr that draws it
    std::string model;               // its world-space model path (lpc\construct\live\...)
};

struct KitStyle { std::string id, label; };   // Forge10: "wood", "Wood"
bool KitLoad(std::string* why);                              // reads nativePC\lpc\construct\kit\kit.txt (again)
const std::vector<KitPieceInfo>& KitPieces();
const KitPieceInfo* KitFind(const std::string& name);
// makes the collision and the look at pos (ground point, cm) turned by yawDeg (0 = front to +z)
// Forge5: pitch / roll tilt it (construct_rot.h: R = Ry(yaw) Rx(pitch) Rz(roll) about the bottom centre)
// Forge10: style = a surface id of KitStyles() ("" or unknown = the piece's default); the look is a lit uPlanetModel
bool KitPlace(const std::string& name, const float pos[3], float yawDeg, KitPlaced* out, std::string* why, float pitchDeg = 0.f, float rollDeg = 0.f,
              const std::string& style = std::string());
const std::vector<KitStyle>& KitStyles();
std::string KitStyleFor(const std::string& piece, const std::string& style);   // the style it gets
bool KitObjectLook();                                        // [Construct] KitLook=1 (0: the old flat scenery copy)
void KitSetObjectLook(bool on);
void KitRemove(KitPlaced* p);                                // both gone (nothing if the area changed since)
void KitCleanFiles();                                        // deletes old live models (start-up)
std::string KitStatus();                                     // for the door / F11
// the play-test bake's Havok body (work\lp1-port\construct_bake.py writes one world-space .hkx of every placed piece): grenades,
// debris and the cursor ray hit pieces through it. rel = path under nativePC without .hkx; empty = unload only
bool KitHavokLoad(const std::string& rel, std::string* why);
std::string KitHavokStatus();
void ConstructKitInit();                                     // start-up / door enable: clean old live models, load the kit
