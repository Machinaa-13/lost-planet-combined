// Thermal 2026-11-24: the THERMAL ENERGY host rule (Modifiers > THERMAL ENERGY, [Rules] ThermalEnergy) and the small
// host-rules channel it uses in co-op (lp1_teng.cpp; notes\engine\units-and-characters.md "T-ENG rules").
#pragma once
#include <string>

enum class TengMode { Normal = 0, Lp1Drain = 1, Infinite = 2 };

TengMode TengModeNow();          // the rule in force for this player (a co-op guest: the host's choice)
const char* TengModeName(TengMode m);
bool TengModeFromHost();         // true when the value came from the session host (co-op guest)

// Host rules (co-op): the host publishes its LPC.ini [Rules] section through our xlive.dll (session lobby data
// "rules"); a guest's HostRule() answers from that copy, everyone else from their own LPC.ini. "" = not set.
std::string HostRule(const char* key, bool* fromHost = nullptr);
bool TengDoorGet(const char* name, double* v);   // door fields teng.* (door/fields.cpp)
