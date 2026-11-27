// Supplier 2026-11-26: the T-ENG SUPPLIER host rule ([Rules] TEngSupplier = On | Off, default On), teng_supplier.cpp.
#pragma once

void TengSupplierInstall();                          // main.cpp, after Lp1MissionInstall (HostRule needs lp1_teng's ini)
void TengSupplierFrame();                            // game thread, every frame (dev\warp.cpp hkAreaMove)
bool TengSupplierRule();                             // true = On (players carry LP2's T-ENG Supplier), false = Off
bool TengSupplierDoorGet(const char* name, double* v);  // door teng.supplier* counters (door\fields.cpp)
