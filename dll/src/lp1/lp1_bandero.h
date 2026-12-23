// Bandero's pistol (Bandero, 2026-12-10): LP1's demo-only wp0b as a real weapon, LP2's handgun uWp0C variant 0x0B.
#pragma once
#include <cstdint>

constexpr uint32_t kBanderoId = 0x040C000Bu;          // uWp0C (cat 4, model 0x0C, sub 0) + variant 0x0B (LP1's wp0b)
constexpr const char* kBanderoName = "Bandero's Pistol";

bool Lp1BanderoIs(const void* weapon);                 // a uWp0C unit with variant 0x0B
bool Lp1BanderoIsId(uint32_t typeId);                  // == kBanderoId
void Lp1BanderoAdopt(void* weapon);                    // make a uWp0C unit Bandero's (variant, rows, model); idempotent
bool Lp1BanderoAllowed();                              // host rule ARSENAL lets an LP1 weapon in (not "LP2 only")
bool Lp1BanderoDoorGet(const char* name, double* v);
void Lp1BanderoFrame();
void Lp1BanderoBeforeSpawn(int idx, void* rec);   // teng_supplier.cpp hkSpawn, keep 0: put 0x040C000B back in the record                 // game thread, every frame (dev\warp.cpp hkAreaMove): the carry record   // door lp1.bandero* fields
