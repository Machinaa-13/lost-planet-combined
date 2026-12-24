// LP1's star filter and soft bloom in its cut-scenes (lp1_glare.cpp; Room1 2026-12-23)
#pragma once
#include <string>
struct IDXGISwapChain;

struct Lp1Glare {   // LP1 uToneMapFilter's keyed values
    bool star = false, bloom = false;
    float starThreshold = 0, starOffset = 1, starColor[3] = {1, 1, 1}, starScale = 1, starInclination = 0, starSat = 0;
    float bloomThreshold = 0, bloomOffset = 1, bloomColor[3] = {1, 1, 1}, bloomScale = 1;
};

void Lp1GlareAttachDevice(IDXGISwapChain* sc);
void Lp1GlareSet(const Lp1Glare* s);
bool Lp1GlareTune(const std::string& name, int v);
void Lp1GlareStatus(double out[10]);   // on star bloom active tmShaders addShaders tmDraws starDraws bloomDraws lp2BloomSkipped
