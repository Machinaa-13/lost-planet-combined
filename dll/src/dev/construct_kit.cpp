// Construct building blocks (Forge2, 2026-12-08). See construct_kit.h and notes\construct.md "Building blocks".
//
// LP2 pieces used (LP2DX11; notes\engine\collision.md "Runtime collision for placed objects", rendering.md "Scenery
// units made at runtime"):
//   sPlanetCollision* = *(0x018DE7E4); every call below is thiscall on it (ECX), checked at uOm86a7::vfunc_06's calls.
//   0x0083F290 loadCollisionSlot(path, mode 3 = walk + bullet, forceNew 1, owner != 0, linkOwner 0, group 0) RET 0x18
//              -> entry id (-1 / 0 = failed). getResource(rCollision, path, 1): a loose nativePC\<path>.sbc loads.
//   0x004BE0B0 setPartMatrixNow(id, part 0, MtVector3* pos, MtQuaternion* rot, reset) RET 0x14
//   0x004C0840 setPartActive(id, part, bool) RET 0xC;  0x004BCC00 unregisterSlot(id) RET 4
//   uScr newInstance 0x00DD2B20, setModel = vtable +0x44 (RET 4), sUnit::addUnitToLine 0x004A1900 (line 35), kill
//   = vtable +0x30. A scenery uScr draws only at the origin: the model is written in world space per placed piece.
//   getResource 0x0049FE10 (g_sPlanetResource 0x018D0CCC; rModel DTI 0x018E16D0, rTexture DTI 0x018E16B0),
//   releaseResource 0x0049E4A0. Textures first: the model asks for them cache-only.
// Forge10 (2026-12-23), the solid look ([Construct] KitLook=1, default): that scenery copy is NOT in the depth buffer
// (effects, characters, other scenery and the post fog draw over it: the pale, see-through walls in s104's haze) and
// stage lights don't reach it (lightmap only), nor does it cast a shadow (trans mode 0x08 and mesh mask 0x0008 tried
// on uScr and on uActorModel: nothing). So each piece is a plain uPlanetModel (DTI 0x01855604, newInstance 0x008C2000,
// as lp1_crumble_live.cpp's break pieces) showing <piece>_<style>.mod, an object model in model space (one joint,
// vertex 0x01CB8011, Om8250's lit material, mesh mask 0xFFFF): pos +0x30, quaternion +0x40, scale +0x50, light group
// +0x14C / attr +0x150 copied from the stage's own objects on line 26 (else 0x2000 / 6), setModel = vtable +0x44, line
// 26, then mTransMode +0x08 |= 0x08 (casts a shadow; without it none). It is lit per pixel by the stage, casts a shadow
// and hides what is behind it. KitLook=0: the old scenery copy.
#include "../lpc.h"
#include "construct_kit.h"
#include "construct_rot.h"
#include "../lp2_locks.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>

namespace {

typedef unsigned char u8;
constexpr DWORD kPlanetResource = 0x018D0CCC, kPlanetUnit = 0x018D0CD0, kPlanetCollision = 0x018DE7E4;
void* const kModelDti = (void*)0x018E16D0;
void* const kTexDti = (void*)0x018E16B0;
void* const kColDti = (void*)0x018E21BC;   // rCollision
void* const kHkDti = (void*)0x018C715C;    // rHkCollision (.hkx)
constexpr DWORD kPlanetHavok = 0x01852190; // sPlanetHavok (= g_sHavok)
void* const kScrDti = (void*)0x018927BC;
constexpr int kScrLine = 35;
constexpr float kDeg = 3.14159265f / 180.f;

using GetResource_t = void*(__fastcall*)(void* self, void* edx, void* dti, const char* path, uint32_t flags);
using Release_t = void(__fastcall*)(void* self, void* edx, void* res);
using NewInstance_t = void*(__fastcall*)(void* dti, void* edx);
using AddUnit_t = int(__fastcall*)(void* su, void* edx, unsigned line, void* unit);
using VoidV_t = void(__fastcall*)(void* self, void* edx);
using SetModel_t = void(__fastcall*)(void* self, void* edx, void* model);
using LoadSlot_t = int(__fastcall*)(void* pc, void* edx, const char* path, int mode, int forceNew, void* owner, void* link, int group);
using SetMatrix_t = void(__fastcall*)(void* pc, void* edx, int id, int part, const float* pos, const float* quat, int reset);
using SetActive_t = char(__fastcall*)(void* pc, void* edx, int id, int part, int on);
using Unregister_t = void(__fastcall*)(void* pc, void* edx, int id);
using HkLoad_t = int(__fastcall*)(void* ph, void* edx, const char* path, int slot);   // 0x0084B950 RET 8
using HkUnload_t = void(__fastcall*)(void* ph, void* edx, int slot);                 // 0x0084BA40 RET 4

template <class T> bool Rd(const void* p, T* out) { __try { *out = *(const T*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
u8* Ptr(DWORD a) { u8* p = nullptr; Rd((void*)a, &p); return p; }
void* Slot(void* o, int off) { void* v = nullptr; if (!Rd(o, &v) || !v) return nullptr; void* f = nullptr; Rd((u8*)v + off, &f); return f; }

struct Piece {
    KitPieceInfo info;
    std::map<std::string, std::string> looks;   // Forge10: style -> object model path (kit.txt 'look' lines)
    unsigned vb = 0, vcount = 0, stride = 0, box = 0, group = 0;
    std::vector<u8> mod;   // model-space template (read once)
    void* colRes = nullptr; // our reference on its rCollision: loadCollisionSlot asks through sPlanetResource slot 11,
                            // which ORs in 0x80 (cache / archives only), so a loose .sbc must be in the cache first
};
std::vector<KitPieceInfo> g_infos;
std::map<std::string, Piece> g_pieces;
std::vector<std::string> g_texs;
std::vector<KitStyle> g_styles;                  // Forge10
std::map<std::string, void*> g_lookRes;          // Forge10: object model path -> our rModel reference (session)
std::vector<void*> g_texHeld;                    // Forge10: our references on the kit's textures (session)
constexpr int kObjLine = 26;                     // the line LP2's objects (uOm...) move on
unsigned g_seq;
__declspec(align(16)) u8 g_owner[0x400];   // loadCollisionSlot's owner: only tested for non-zero (asm)

std::wstring Native(const std::string& rel) { return g_gameDir + L"\\nativePC\\" + std::wstring(rel.begin(), rel.end()); }

bool ReadFile(const std::wstring& p, std::vector<u8>* out) {
    FILE* f = _wfopen(p.c_str(), L"rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    out->resize(n > 0 ? n : 0);
    bool ok = n > 0 && fread(out->data(), 1, n, f) == (size_t)n;
    fclose(f);
    return ok;
}

// rotation about +y by yaw (LP2: facing (sin, 0, cos)); row vectors
void Turn(float c, float s, const float in[3], float out[3]) {
    out[0] = in[0] * c + in[2] * s;
    out[1] = in[1];
    out[2] = -in[0] * s + in[2] * c;
}
float* F(u8* b, size_t off) { return (float*)(b + off); }
void TurnU8(const ConRot& R, u8* v) {   // Forge5: full rotation
    float n[3] = {(v[0] - 127) / 127.f, (v[1] - 127) / 127.f, (v[2] - 127) / 127.f}, o[3];
    R.apply(n, o);
    for (int i = 0; i < 3; i++) { int q = (int)lroundf(o[i] * 127.f + 127.f); v[i] = (u8)(q < 0 ? 0 : q > 254 ? 254 : q); }
}

// the model-space template turned and moved into world space: vertices, bounds, sphere, the mesh box's OBB
std::vector<u8> WorldModel(const Piece& p, const float pos[3], const ConRot& R) {
    std::vector<u8> m = p.mod;
    auto place = [&](const float in[3], float out[3]) { R.apply(in, out); for (int i = 0; i < 3; i++) out[i] += pos[i]; };
    for (unsigned i = 0; i < p.vcount; i++) {
        u8* v = m.data() + p.vb + i * p.stride;
        float w[3];
        place(F(v, 0), w);
        memcpy(v, w, 12);
        TurnU8(R, v + 12);   // normal
        TurnU8(R, v + 16);   // tangent
    }
    auto sphere = [&](size_t off) { float w[3]; place(F(m.data(), off), w); memcpy(m.data() + off, w, 12); };
    auto aabb = [&](size_t mn, size_t mx) {
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        const float* a = F(m.data(), mn); const float* b = F(m.data(), mx);
        for (int k = 0; k < 8; k++) {
            float q[3] = {(k & 1) ? b[0] : a[0], (k & 2) ? b[1] : a[1], (k & 4) ? b[2] : a[2]}, w[3];
            place(q, w);
            for (int i = 0; i < 3; i++) { lo[i] = fminf(lo[i], w[i]); hi[i] = fmaxf(hi[i], w[i]); }
        }
        memcpy(m.data() + mn, lo, 12);
        memcpy(m.data() + mx, hi, 12);
    };
    sphere(0x40);
    aabb(0x50, 0x60);
    sphere(p.group + 16);
    size_t b = p.box;
    sphere(b + 0x10);
    aabb(b + 0x20, b + 0x30);
    float rows[16] = {R.m[0][0], R.m[1][0], R.m[2][0], 0, R.m[0][1], R.m[1][1], R.m[2][1], 0, R.m[0][2], R.m[1][2], R.m[2][2], 0, 0, 0, 0, 1};   // row i = R * axis i
    float oc[3];
    place(F(m.data(), b + 0x70), oc);   // the OBB centre (model space in the template)
    rows[12] = oc[0]; rows[13] = oc[1]; rows[14] = oc[2];
    memcpy(m.data() + b + 0x40, rows, 64);
    return m;
}

void* GetRes(void* dti, const char* path) {
    Lp2LockSnap snap;
    __try {
        u8* sr = Ptr(kPlanetResource);
        return sr ? ((GetResource_t)0x0049FE10)(sr, nullptr, dti, path, 1) : nullptr;
    } __except (Lp2LockFault(GetExceptionCode(), snap, "construct_kit.cpp:GetRes")) { return nullptr; }
}
void Release(void* r) {
    Lp2LockSnap snap;
    __try { u8* sr = Ptr(kPlanetResource); if (sr && r) ((Release_t)0x0049E4A0)(sr, nullptr, r); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "construct_kit.cpp:Release")) {}
}
u8* NewScr(void* model, std::string* why) {
    Lp2LockSnap snap;
    __try {
        u8* u = (u8*)((NewInstance_t)0x00DD2B20)(kScrDti, nullptr);
        if (!u) { *why = "uScr newInstance returned null"; return nullptr; }
        ((SetModel_t)Slot(u, 0x44))(u, nullptr, model);
        u8* su = Ptr(kPlanetUnit);
        if (!su || !((AddUnit_t)0x004A1900)(su, nullptr, kScrLine, u)) { *why = "addUnitToLine failed"; return nullptr; }
        return u;
    } __except (Lp2LockFault(GetExceptionCode(), snap, "construct_kit.cpp:NewScr")) { *why = "creating the uScr faulted (caught)"; return nullptr; }
}
// Forge10: the light group / attr the stage's own objects use (line 26); LP1 stages and LP2 chapters differ
void ObjLight(uint32_t* group, uint32_t* attr) {
    *group = 0x2000; *attr = 6;   // LP2's objects on LP1 stages (uOm7115 / uOm7119 / uOm7100; lp1_crumble_live.cpp)
    u8* su = Ptr(kPlanetUnit);
    u8* u = nullptr;
    if (!su || !Rd(su + 0x20 + kObjLine * 0x18 + 0xC, &u)) return;
    std::map<uint64_t, int> seen;
    for (int n = 0; u && n < 2000; n++) {
        uint32_t g = 0, a = 0;
        if (Rd(u + 0x14C, &g) && Rd(u + 0x150, &a) && g > 1) seen[((uint64_t)g << 32) | a]++;
        if (!Rd(u + 0xC, &u)) break;
    }
    int best = 0;
    for (auto& kv : seen) if (kv.second > best) { best = kv.second; *group = (uint32_t)(kv.first >> 32); *attr = (uint32_t)kv.first; }
}
u8* NewObj(void* model, const float pos[3], const ConRot& R, std::string* why) {
    uint32_t group, attr;
    ObjLight(&group, &attr);
    __declspec(align(16)) float p[4] = {pos[0], pos[1], pos[2], 0.f}, q[4], s[4] = {1.f, 1.f, 1.f, 0.f};
    R.quat(q);
    Lp2LockSnap snap;
    __try {
        u8* u = (u8*)((NewInstance_t)0x008C2000)((void*)0x01855604, nullptr);
        if (!u) { *why = "uPlanetModel newInstance returned null"; return nullptr; }
        memcpy(u + 0x30, p, 16); memcpy(u + 0x40, q, 16); memcpy(u + 0x50, s, 16);
        *(uint32_t*)(u + 0x14C) = group; *(uint32_t*)(u + 0x150) = attr;
        ((SetModel_t)Slot(u, 0x44))(u, nullptr, model);
        u8* su = Ptr(kPlanetUnit);
        if (!su || !((AddUnit_t)0x004A1900)(su, nullptr, kObjLine, u)) { *why = "addUnitToLine failed"; return nullptr; }
        *(uint32_t*)(u + 0x08) |= 0x08;   // cUnit mTransMode: 0x08 casts a shadow (a new one has 0x27; the stage's objects 0x210D)
        return u;
    } __except (Lp2LockFault(GetExceptionCode(), snap, "construct_kit.cpp:NewObj")) { *why = "creating the uPlanetModel faulted (caught)"; return nullptr; }
}
bool KillUnit(u8* u) {
    Lp2LockSnap snap;
    __try { ((VoidV_t)Slot(u, 0x30))(u, nullptr); return true; }
    __except (Lp2LockFault(GetExceptionCode(), snap, "construct_kit.cpp:KillUnit")) { return false; }
}
int LoadCol(const char* path, std::string* why) {
    Lp2LockSnap snap;
    __try {
        u8* pc = Ptr(kPlanetCollision);
        if (!pc) { *why = "no sPlanetCollision"; return -1; }
        return ((LoadSlot_t)0x0083F290)(pc, nullptr, path, 3, 1, g_owner, nullptr, 0);
    } __except (Lp2LockFault(GetExceptionCode(), snap, "construct_kit.cpp:LoadCol")) { *why = "loadCollisionSlot faulted (caught)"; return -1; }
}
bool PlaceCol(int id, const float pos[3], const ConRot& R) {
    __declspec(align(16)) float p[4] = {pos[0], pos[1], pos[2], 0.f};
    __declspec(align(16)) float q[4];
    R.quat(q);   // Forge5: yaw / pitch / roll
    Lp2LockSnap snap;
    __try {
        u8* pc = Ptr(kPlanetCollision);
        if (!pc) return false;
        ((SetMatrix_t)0x004BE0B0)(pc, nullptr, id, 0, p, q, 1);
        ((SetActive_t)0x004C0840)(pc, nullptr, id, 0, 1);
        return true;
    } __except (Lp2LockFault(GetExceptionCode(), snap, "construct_kit.cpp:PlaceCol")) { return false; }
}
void DropCol(int id) {
    Lp2LockSnap snap;
    __try { u8* pc = Ptr(kPlanetCollision); if (pc) ((Unregister_t)0x004BCC00)(pc, nullptr, id); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "construct_kit.cpp:DropCol")) {}
}

void HkUnload(u8* ph, int slot) {
    Lp2LockSnap snap;
    __try { ((HkUnload_t)0x0084BA40)(ph, nullptr, slot); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "construct_kit.cpp:HkUnload")) {}
}
int HkLoad(u8* ph, const char* path) {
    Lp2LockSnap snap;
    __try { return ((HkLoad_t)0x0084B950)(ph, nullptr, path, 0); }
    __except (Lp2LockFault(GetExceptionCode(), snap, "construct_kit.cpp:HkLoad")) { return -1; }
}

int g_hkSlot = -1;              // sPlanetHavok object slot of the bake's body
unsigned g_hkExits;
std::string g_hkPath;

}  // namespace

bool KitHavokLoad(const std::string& rel, std::string* why) {
    u8* ph = Ptr(kPlanetHavok);
    if (!ph) { *why = "no sPlanetHavok"; return false; }
    if (g_hkSlot > 0 && g_hkExits == AreaExitCount()) {   // the last bake's body goes first
        HkUnload(ph, g_hkSlot);
        Log("construct kit: Havok slot %d (%s) unloaded", g_hkSlot, g_hkPath.c_str());
    }
    g_hkSlot = -1;
    g_hkPath.clear();
    if (rel.empty()) return true;
    // loadObjectSlot asks through sPlanetResource slot 11 (0x80: cache / archives only): put the loose file in the cache
    void* res = GetRes(kHkDti, rel.c_str());
    if (!res) { *why = "rHkCollision " + rel + ".hkx didn't load"; return false; }
    int slot = HkLoad(ph, rel.c_str());
    Release(res);   // the slot holds its own reference
    if (slot <= 0 || slot > 0xFE) { *why = "loadObjectSlot(" + rel + ") gave " + std::to_string(slot); return false; }
    g_hkSlot = slot;
    g_hkExits = AreaExitCount();
    g_hkPath = rel;
    Log("construct kit: Havok slot %d <- %s", slot, rel.c_str());
    return true;
}

std::string KitHavokStatus() {
    if (g_hkSlot <= 0 || g_hkExits != AreaExitCount()) return "none";
    return "slot " + std::to_string(g_hkSlot) + " " + g_hkPath;
}

bool KitLoad(std::string* why) {
    std::vector<u8> txt;
    if (!ReadFile(Native("lpc\\construct\\kit\\kit.txt"), &txt)) { if (why) *why = "no lpc\\construct\\kit\\kit.txt (run work\\lp1-port\\construct_kit.py)"; return false; }
    g_infos.clear();
    for (auto& kv : g_pieces) if (kv.second.colRes) Release(kv.second.colRes);
    g_pieces.clear();
    g_texs.clear();
    g_styles.clear();
    for (auto& kv : g_lookRes) if (kv.second) Release(kv.second);
    g_lookRes.clear();
    for (void* r : g_texHeld) Release(r);
    g_texHeld.clear();
    std::vector<std::pair<std::string, std::pair<std::string, std::string>>> looks;
    std::string all(txt.begin(), txt.end());
    size_t at = 0;
    while (at < all.size()) {
        size_t e = all.find('\n', at);
        std::string line = all.substr(at, e == std::string::npos ? std::string::npos : e - at);
        at = e == std::string::npos ? all.size() : e + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.rfind("tex ", 0) == 0) { g_texs.push_back(line.substr(4)); continue; }
        if (line.rfind("style ", 0) == 0) {   // Forge10: style <id> <label>
            size_t sp = line.find(' ', 6);
            if (sp != std::string::npos) g_styles.push_back({line.substr(6, sp - 6), line.substr(sp + 1)});
            continue;
        }
        if (line.rfind("look ", 0) == 0) {    // Forge10: look <piece> <style> <model path>
            char pc[64] = {}, st[32] = {}, path[192] = {};
            if (sscanf_s(line.c_str() + 5, "%63s %31s %191s", pc, (unsigned)sizeof(pc), st, (unsigned)sizeof(st), path, (unsigned)sizeof(path)) == 3)
                looks.push_back({pc, {st, path}});
            continue;
        }
        if (line.rfind("piece ", 0) != 0) continue;
        char name[64] = {}, kind[32] = {};
        Piece p;
        int used = 0;
        if (sscanf_s(line.c_str() + 6, "%63s %31s %f %f %f %u %u %u %u %u %n", name, (unsigned)sizeof(name), kind, (unsigned)sizeof(kind),
                     &p.info.size[0], &p.info.size[1], &p.info.size[2], &p.vb, &p.vcount, &p.stride, &p.box, &p.group, &used) < 10)
            continue;
        p.info.name = name;
        p.info.kind = kind;
        p.info.label = line.substr(6 + used);
        if (!ReadFile(Native("lpc\\construct\\kit\\" + p.info.name + ".mod"), &p.mod) || p.vb + p.vcount * p.stride > p.mod.size() ||
            p.box + 0x90 > p.mod.size() || p.stride < 20) {
            Log("construct kit: %s: model missing or not as kit.txt says", name);
            continue;
        }
        g_infos.push_back(p.info);
        g_pieces[p.info.name] = std::move(p);
    }
    int nl = 0;
    for (auto& l : looks) {
        auto it = g_pieces.find(l.first);
        if (it == g_pieces.end() || GetFileAttributesW(Native(l.second.second + ".mod").c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        it->second.looks[l.second.first] = l.second.second;
        nl++;
    }
    for (auto& i : g_infos) {   // the default style: the piece's kind, if it has that look
        auto& lk = g_pieces[i.name].looks;
        i.style = lk.count(i.kind) ? i.kind : lk.empty() ? std::string() : lk.begin()->first;
        g_pieces[i.name].info.style = i.style;
    }
    Log("construct kit: %zu pieces, %zu textures, %zu styles, %d object looks (lpc\\construct\\kit)", g_infos.size(), g_texs.size(), g_styles.size(), nl);
    if (g_infos.empty() && why) *why = "kit.txt lists no usable piece";
    return !g_infos.empty();
}

const std::vector<KitPieceInfo>& KitPieces() { return g_infos; }
const std::vector<KitStyle>& KitStyles() { return g_styles; }
bool g_kitLook = true;   // Forge10: [Construct] KitLook (1 the lit object look, 0 the old scenery copy); door construct kitlook
bool KitObjectLook() { return g_kitLook; }
void KitSetObjectLook(bool on) { g_kitLook = on; }
std::string KitStyleFor(const std::string& piece, const std::string& style) {
    auto it = g_pieces.find(piece);
    if (it == g_pieces.end()) return style;
    if (!style.empty() && it->second.looks.count(style)) return style;
    return it->second.info.style;
}
const KitPieceInfo* KitFind(const std::string& name) {
    auto it = g_pieces.find(name);
    return it == g_pieces.end() ? nullptr : &it->second.info;
}

void KitCleanFiles() {
    std::wstring dir = Native("lpc\\construct\\live");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*.mod").c_str(), &fd);
    int n = 0;
    if (h != INVALID_HANDLE_VALUE) {
        do { if (DeleteFileW((dir + L"\\" + fd.cFileName).c_str())) n++; } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (n) Log("construct kit: %d old live models deleted", n);
}

bool KitPlace(const std::string& name, const float pos[3], float yawDeg, KitPlaced* out, std::string* why, float pitchDeg, float rollDeg,
              const std::string& style) {
    ConRot R(yawDeg, pitchDeg, rollDeg);
    auto it = g_pieces.find(name);
    if (it == g_pieces.end()) { *why = "no kit piece '" + name + "'"; return false; }
    Piece& p = it->second;
    // collision first: it is what matters for play
    std::string col = "lpc\\construct\\kit\\" + name;
    if (!p.colRes) p.colRes = GetRes(kColDti, col.c_str());   // held for the session (a few KB)
    if (!p.colRes) { *why = "rCollision " + col + ".sbc didn't load"; return false; }
    int id = LoadCol(col.c_str(), why);
    if (id <= 0) { if (why->empty()) *why = "loadCollisionSlot(" + col + ") gave " + std::to_string(id); return false; }
    if (!PlaceCol(id, pos, R)) { DropCol(id); *why = "placing the collision faulted (caught)"; return false; }
    out->col = id;
    out->exits = AreaExitCount();
    // Forge10: the look as a lit object (its own position and rotation; one model per piece and style, shared)
    std::string st = KitStyleFor(name, style);
    auto lk = p.looks.find(st);
    if (g_kitLook && lk != p.looks.end()) {
        if (g_texHeld.empty()) for (auto& t : g_texs) if (void* r = GetRes(kTexDti, t.c_str())) g_texHeld.push_back(r);
        void*& model = g_lookRes[lk->second];
        if (!model) model = GetRes(kModelDti, lk->second.c_str());
        std::string w;
        u8* u = model ? NewObj(model, pos, R, &w) : nullptr;
        if (!u) { *why = model ? w : "model " + lk->second + " didn't load"; Log("construct kit: %s: %s (collision kept)", name.c_str(), why->c_str()); return true; }
        out->scr.set(u);
        return true;
    }
    // the look: a world-space copy of the model on a runtime uScr
    std::vector<u8> m = WorldModel(p, pos, R);
    char rel[96];
    _snprintf_s(rel, _TRUNCATE, "lpc\\construct\\live\\%s_%lu_%u", name.c_str(), GetCurrentProcessId(), ++g_seq);
    std::wstring dir = Native("lpc\\construct\\live");
    CreateDirectoryW(Native("lpc\\construct").c_str(), nullptr);
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring file = Native(std::string(rel) + ".mod");
    FILE* f = _wfopen(file.c_str(), L"wb");
    if (!f || fwrite(m.data(), 1, m.size(), f) != m.size()) { if (f) fclose(f); *why = "can't write " + std::string(rel); Log("construct kit: %s", why->c_str()); return true; }
    fclose(f);
    out->model = rel;
    std::vector<void*> held;
    for (auto& t : g_texs) if (void* r = GetRes(kTexDti, t.c_str())) held.push_back(r);
    void* model = GetRes(kModelDti, rel);
    std::string w;
    u8* u = model ? NewScr(model, &w) : nullptr;
    if (model) Release(model);
    for (void* r : held) Release(r);
    if (!u) { *why = model ? w : "model " + std::string(rel) + " didn't load"; Log("construct kit: %s: %s (collision kept)", name.c_str(), why->c_str()); return true; }
    out->scr.set(u);
    return true;
}

void KitRemove(KitPlaced* p) {
    if (p->col > 0 && p->exits == AreaExitCount()) DropCol(p->col);
    p->col = -1;
    if (u8* u = p->scr.get()) KillUnit(u);
    p->scr.clear();
    if (!p->model.empty()) DeleteFileW(Native(p->model + ".mod").c_str());   // the resource keeps its copy in memory
    p->model.clear();
}

void ConstructKitInit() {
    static bool done;
    if (done) return;
    done = true;
    g_kitLook = GetPrivateProfileIntW(L"Construct", L"KitLook", 1, (g_gameDir + L"\\LPC.ini").c_str()) != 0;   // Forge10
    KitCleanFiles();
    std::string why;
    if (!KitLoad(&why)) Log("construct kit: %s", why.c_str());
}

std::string KitStatus() {
    char b[96];
    _snprintf_s(b, _TRUNCATE, "%zu pieces, %zu textures, %u placed so far", g_infos.size(), g_texs.size(), g_seq);
    return b;
}
