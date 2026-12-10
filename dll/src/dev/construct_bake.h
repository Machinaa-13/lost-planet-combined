// Construct's play-test bake runner (Forge3, 2026-12-09): the DLL starts work\lp1-port\construct_bake.py --job on its
// own when you enter play-test with changed building blocks, so no agent or door step is needed (notes\construct.md
// "Building blocks"). The nav builder is Python (lp1_lnv); dev PCs use their Python, the tester kit its bundled one.
// This file only runs the process: the job file in, the result file out. construct.cpp decides when to bake and does
// the reload, Play and Havok body afterwards. Game thread only.
#pragma once
#include <string>

struct BakeResult {
    bool ok = false, hkx = false;
    std::string stem, table, error;   // stem: lpc\construct\bake\<map>_<hhmmss> (no extension)
    int pieces = 0;
    double seconds = 0;               // the script's own time
};

// writes nativePC\lpc\construct\bake\job_<map>.json (jobJson) and starts the script; false + why if there is no
// Python or no script, or the process didn't start
bool BakeLaunch(const std::string& map, const std::string& jobJson, std::string* why);
int BakePoll(BakeResult* r);          // 0 nothing running, 1 running, 2 just finished (r filled; then 0 again)
void BakeCancel();                    // kills a running bake
double BakeRunningSeconds();
void BakeSetScript(const std::string& path);   // door (tests): the script of the tree under test; "" = the default
std::string BakeWhere();              // "python <exe> script <path>" or why not, for the door / F11
