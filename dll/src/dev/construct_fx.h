// Construct's lights, effects and sound emitters (Forge8, 2026-12-22): LP2 calls behind a small interface so
// construct.cpp keeps to the layout. Game thread only (Construct's tick / the door's safe point).
//
//   Lights: our own uPointLight units (LP2's class, made with its DTI newInstance and put on the effect-light line 58,
//   where uPlanetEffectVFR's synchro lights live). They light characters, Vital Suits, objects and our building blocks;
//   LP2's lightmapped scenery takes no point light (notes\engine\rendering.md, Horizon).
//   Effects: any effect list (.efl) this map has in the resource cache, spawned with sPlanetEffectVFR::createEffect.
//   Sounds: any SE bank (rSoundRequest) this map has in the cache, one request played at a point (sSound 0x00577060).
// "What this map has" = a walk over sResource's cache table (4096 x 4 slots at +0x4038), by resource class.
#pragma once
#include <string>
#include <vector>

struct ConstructFxReq { int number; bool pos3d; };   // one request of an SE bank: its number, positional or 2D

std::vector<std::string> ConstructFxEffects();      // .efl paths resident now, sorted
std::vector<std::string> ConstructFxBanks();        // rSoundRequest paths resident now, sorted
std::vector<ConstructFxReq> ConstructFxRequests(const std::string& bank);   // the bank's requests (empty: not loaded)

// lights: colour preset (ConstructFxColourName), brightness x, range cm. Returns the unit (null + why on failure)
void* ConstructFxLight(const float pos[3], int colour, float bright, float range, std::string* why);
int ConstructFxColourCount();
const char* ConstructFxColourName(int k);

void* ConstructFxEffect(const std::string& path, const float pos[3], float yaw, std::string* why);
bool ConstructFxSound(const std::string& bank, int request, const float pos[3], std::string* why);
void ConstructFxSoundStop(const std::string& bank, int request);
bool ConstructFxKill(void* unit);                   // a light or effect unit (vtable slot 12)
void ConstructFxForget();                           // map change: give back our references to the map's resources
