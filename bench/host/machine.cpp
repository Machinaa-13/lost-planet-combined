#include "machine.h"

std::vector<std::string> g_imports;
Setup g_setup;
std::unordered_map<u32, u8> g_role;
std::map<u32, Stub> g_stubs;
std::set<int> g_hidden;
std::vector<Read> g_reads; std::vector<Cmp> g_cmps; std::map<Outcome, u32> g_edges; u32 g_steps;

size_t g_stateLost;
u32 g_oursFrom, g_oursTo; int g_learned; volatile ULONGLONG g_deadline;
namespace {
u32 g_dataLo, g_dataHi;                       // .data
std::vector<u8> g_data;                       // its content before anything ran
struct StPage { u64 off; };
std::unordered_map<u32, StPage> g_state;      // recorded pages: page address -> offset in the state file
HANDLE g_stateFile = INVALID_HANDLE_VALUE;
std::map<u32, u32> g_objOf;                   // location -> object number
std::vector<u8> g_objDepth;                   // how many pointers away from the arguments
std::vector<u32> g_objLoc;                    // object number -> location that points to it
std::unordered_map<u32, u32> g_ovl;           // byte overlays of the current case: address -> byte
std::unordered_set<u32> g_ovPages;
Case g_case;
std::set<u32> g_live;                         // managed pages that are accessible now
Run* g_run;
volatile LONG g_active, g_inHandler; volatile DWORD g_started; HANDLE g_mainThread;
bool g_step; int g_variant; bool g_ours, g_newRole;   // newRole: a field turned out to hold a float, its content changes
u32 g_cur;                                    // instruction being executed (stepping)
Origin g_reg[8], g_regH[4], g_xmm[8], g_st[8]; std::unordered_map<u32, Origin> g_stk;
Origin g_callFrom; u32 g_pushRun; int g_lastStub = -1;
std::map<u32, int> g_stubCalls;
constexpr u32 STEP_LIMIT = 100000;

// ---- registers for the thunk
struct Regs { u32 vA, vC, vD, vB, vSP, vBP, vSI, vDI; } g_in, g_out;
u32 g_target, g_hostEsp, g_fs0, g_fs4, g_fs8, g_mx, g_trap; u16 g_cw, g_sw; double g_st0; __declspec(align(16)) u32 g_xm[32];
u32 g_stubRet, g_stubEax, g_stubEdx, g_stubEcx; float g_stubF; u32 g_hostMx; u16 g_hostCw;
void Ret(); void Bail();

__declspec(naked) void Thunk() {
    __asm {
        push ebp
        push ebx
        push esi
        push edi
        mov g_hostEsp, esp
        stmxcsr g_hostMx
        fnstcw g_hostCw
        mov eax, fs:[0]
        mov g_fs0, eax
        mov eax, fs:[4]
        mov g_fs4, eax
        mov eax, fs:[8]
        mov g_fs8, eax
        mov eax, 0x2E100000
        mov fs:[4], eax
        mov eax, 0x2E000000
        mov fs:[8], eax
        fninit
        fldcw g_cw
        ldmxcsr g_mx
        movaps xmm0, xmmword ptr g_xm
        movaps xmm1, xmmword ptr g_xm+16
        movaps xmm2, xmmword ptr g_xm+32
        movaps xmm3, xmmword ptr g_xm+48
        movaps xmm4, xmmword ptr g_xm+64
        movaps xmm5, xmmword ptr g_xm+80
        movaps xmm6, xmmword ptr g_xm+96
        movaps xmm7, xmmword ptr g_xm+112
        mov esp, g_in.vSP
        mov eax, g_in.vA
        mov ecx, g_in.vC
        mov edx, g_in.vD
        mov ebx, g_in.vB
        mov ebp, g_in.vBP
        mov esi, g_in.vSI
        mov edi, g_in.vDI
        push g_trap
        popfd
        jmp dword ptr g_target
    }
}
__declspec(naked) void Ret() {
    __asm {
        mov g_out.vA, eax
        mov g_out.vC, ecx
        mov g_out.vD, edx
        mov g_out.vB, ebx
        mov g_out.vSP, esp
        mov g_out.vBP, ebp
        mov g_out.vSI, esi
        mov g_out.vDI, edi
        cld
        fxam
        fnstsw g_sw
        fstp g_st0
        jmp Bail
    }
}
__declspec(naked) void Bail() {
    __asm {
        mov esp, g_hostEsp
        cld
        fninit
        fldcw g_hostCw
        ldmxcsr g_hostMx
        mov eax, g_fs0
        mov fs:[0], eax
        mov eax, g_fs4
        mov fs:[4], eax
        mov eax, g_fs8
        mov fs:[8], eax
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret
    }
}
__declspec(naked) void StubInt() { __asm { mov eax, g_stubEax
    mov ecx, g_stubEcx
    mov edx, g_stubEdx
    jmp dword ptr g_stubRet } }
__declspec(naked) void StubFp() { __asm { fld g_stubF
    mov eax, g_stubEax
    mov ecx, g_stubEcx
    mov edx, g_stubEdx
    jmp dword ptr g_stubRet } }

bool inData(u32 a) { return a >= g_dataLo && a < g_dataHi; }
bool inArena(u32 a) { return a >= ARENA && a < ARENA + ARENA_SIZE; }
bool inStack(u32 a) { return a >= STK && a < STK + STK_SIZE; }
bool isArg(u32 a) { return a >= ENTRY_ESP + 4 && a < ENTRY_ESP + 4 + 4 * MAXARG; }
bool managed(u32 a) { return inArena(a) || inData(a) || g_state.count(a & ~0xFFFu); }
bool isLoc(u32 a) { return a >= RETLOC || isArg(a) || managed(a); }

float niceFloat(u32 h) {
    static const float t[] = {0.f, 1.f, -1.f, 0.5f, 2.f, 10.f, -10.f, 100.f, 1e-8f, 1e6f, 3.1415927f, -0.25f, 30.f, 0.033333335f};
    u32 k = h & 31;
    if (k < 14) return t[k];
    float u = (float)((h >> 8) & 0xFFFF) / 65536.f;
    return k < 22 ? u * 2.f - 1.f : k < 28 ? u * 200.f - 100.f : u * 20000.f - 10000.f;
}
u32 fillDword(u32 a, const Case& c) {      // content of a field nobody has said anything about
    if (c.profile == 1) return 0;
    u32 h = mix(c.seed, a);
    if (c.profile == 2) return h % 4;
    switch (h & 7) {
        case 0: return 0;
        case 1: case 2: return (h >> 8) % 9;
        case 3: case 4: return asU(niceFloat(h >> 3));
        case 5: return h >> 16;
        case 6: { u32 v = mix(h, a); return nanInf(v) ? v & 0xFF7FFFFF : v; }
        default: return (h >> 3) & 0x03030303;
    }
}
u32 objPtr(u32 loc) {
    auto it = g_objOf.find(loc);
    u32 n;
    if (it != g_objOf.end()) n = it->second;
    else { n = (u32)g_objLoc.size(); if (n >= ARENA_SIZE / OBJ) n = 0; else { g_objLoc.push_back(loc); g_objOf[loc] = n; u32 up = inArena(loc) ? (loc - ARENA) / OBJ : ~0u; g_objDepth.push_back(up < g_objDepth.size() ? (u8)min(250, g_objDepth[up] + 1) : 0); } }
    if (n < g_objDepth.size() && g_objDepth[n] > 12) return 0;                                     // a list that never ends: end it here
    return ARENA + n * OBJ + OBJ_BASE;
}
u32 base(u32 a, const Case& c) {           // a: dword aligned or an argument / pseudo location
    u8 role = R_NONE; { auto it = g_role.find(a); if (it != g_role.end()) role = it->second; }
    if (c.profile != 9 || a >= RETLOC || isArg(a)) {
        if (role == R_PTR) return objPtr(a);
        u32 h = mix(c.seed ^ 0x5bd1e995u, a);
        if (role == R_FLOAT) return c.profile == 1 ? 0 : asU(niceFloat(h));
        if (role == R_SMALL) return c.profile == 1 ? 0 : (h & 15) < 12 ? (h >> 4) % 4 : (h & 15) < 15 ? (h >> 4) % 17 : 0xFFFFFFFFu;
    }
    if (inData(a)) {
        u32 v; memcpy(&v, &g_data[a - g_dataLo], 4);
        // a global that is 0 in the file is filled in by the running game: give it a value, not always 0
        return v || c.profile == 9 || role == R_FIXED ? v : fillDword(a, c);
    }
    auto st = g_state.find(a & ~0xFFFu);
    if (st != g_state.end()) {
        static u32 cp = 1; static u8 buf[4096];
        if (cp != (a & ~0xFFFu)) { LARGE_INTEGER o; o.QuadPart = st->second.off; SetFilePointerEx(g_stateFile, o, nullptr, FILE_BEGIN); DWORD n; ReadFile(g_stateFile, buf, 4096, &n, nullptr); cp = a & ~0xFFFu; }
        u32 v; memcpy(&v, buf + (a & 0xFFF), 4); return v;
    }
    return fillDword(a, c);
}
u32 withOv(u32 a, u32 v) {
    if (g_ovl.empty()) return v;
    for (int i = 0; i < 4; i++) { auto it = g_ovl.find(a + i); if (it != g_ovl.end()) v = (v & ~(0xFFu << (8 * i))) | (it->second << (8 * i)); }
    return v;
}
void pageContent(u32 pg, u32* out) {
    for (u32 i = 0; i < 1024; i++) out[i] = base(pg + 4 * i, g_case);
    if (g_ovPages.count(pg)) for (u32 i = 0; i < 1024; i++) out[i] = withOv(pg + 4 * i, out[i]);
}
void makeLive(u32 pg) {
    DWORD old;
    if (!VirtualAlloc((void*)pg, 4096, MEM_COMMIT, PAGE_READWRITE)) { printf("{\"fatal\":\"commit 0x%08x: %lu\"}\n", pg, GetLastError()); fflush(stdout); ExitProcess(3); }
    VirtualProtect((void*)pg, 4096, PAGE_READWRITE, &old);
    pageContent(pg, (u32*)pg);
    g_live.insert(pg);
}

// ---------------------------------------------------------------- looking at the next instruction
bool readable(u32 a, u32 n) {              // no IsBadReadPtr: it faults on purpose, and we are inside the fault handler
    if (a < 0x10000 || a + n < a) return false;
    MEMORY_BASIC_INFORMATION m; if (!VirtualQuery((void*)a, &m, sizeof m) || m.State != MEM_COMMIT || (m.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
    return a + n <= (u32)m.BaseAddress + m.RegionSize;
}
struct Op { hde32s h; bool mem = false; u32 ea = 0; int baseReg = -1, idxReg = -1; bool fs = false; };
u32* R(CONTEXT* c, int r) { static const size_t o[] = {offsetof(CONTEXT, Eax), offsetof(CONTEXT, Ecx), offsetof(CONTEXT, Edx), offsetof(CONTEXT, Ebx), offsetof(CONTEXT, Esp), offsetof(CONTEXT, Ebp), offsetof(CONTEXT, Esi), offsetof(CONTEXT, Edi)}; return (u32*)((u8*)c + o[r]); }
u32 R8(CONTEXT* c, int r) { return r < 4 ? *R(c, r) & 0xFF : (*R(c, r - 4) >> 8) & 0xFF; }

void decode(CONTEXT* c, u32 ip, Op& o) {
    hde32_disasm((void*)ip, &o.h); hde32s& h = o.h;
    o.fs = h.p_seg == PREFIX_SEGMENT_FS;
    if (!(h.flags & F_MODRM) || h.modrm_mod == 3) return;
    o.mem = true; u32 ea = 0;
    if (h.modrm_rm == 4) {
        if (h.sib_index != 4) { o.idxReg = h.sib_index; ea += *R(c, h.sib_index) << h.sib_scale; }
        if (h.sib_base == 5 && h.modrm_mod == 0) ea += h.disp.disp32; else { o.baseReg = h.sib_base; ea += *R(c, h.sib_base); }
    } else if (h.modrm_rm == 5 && h.modrm_mod == 0) ea = h.disp.disp32;
    else { o.baseReg = h.modrm_rm; ea = *R(c, h.modrm_rm); }
    if (h.modrm_mod == 1) ea += (int)(signed char)h.disp.disp8; else if (h.modrm_mod == 2) ea += h.disp.disp32;
    o.ea = ea;
}
bool safeRead(u32 a, int n, u32* v) {      // only pages that are there already, or managed ones (made live)
    if (!a || a + n < a) return false;
    if (managed(a)) { for (u32 p = a & ~0xFFFu; p <= ((a + n - 1) & ~0xFFFu); p += 4096) if (managed(p) && !g_live.count(p)) makeLive(p); }
    else if (!(inStack(a) || (a >= IMG + 0x1000 && a < g_dataLo)) && !readable(a, n)) return false;
    *v = 0; memcpy(v, (void*)a, n); return true;
}
Origin loadOrigin(u32 ea, int size) {
    Origin o;
    if (inStack(ea) && !isArg(ea & ~3u)) { auto it = g_stk.find(ea); if (it != g_stk.end()) return it->second; return o; }
    if (isLoc(ea)) { o.ok = true; o.addr = ea; o.size = (u8)size; o.mask = size == 4 ? 0xFFFFFFFFu : (1u << (8 * size)) - 1; }
    return o;
}
void noteRead(u32 ip, u32 ea, int size, bool flt) {
    if (!isLoc(ea) || g_reads.size() > 60000) return;
    for (int k = 0; k < (size + 3) / 4; k++) {
        u32 v; int n = size < 4 ? size : 4; if (!safeRead(ea + 4 * k, n, &v)) return;
        g_reads.push_back({ea + 4 * k, v, ip, (u8)n, flt});
        if (flt && !(ea & 3) && !g_ours && !inData(ea) && g_case.profile != 9) { u8& r = g_role[ea + 4 * k]; if (r == R_NONE) { r = R_FLOAT; g_newRole = true; g_learned++; } }
    }
}
void noteCmp(u32 ip, const Origin& o, u32 target, u8 kind) { if (o.ok && g_cmps.size() < 60000) g_cmps.push_back({ip, o, target, kind}); }

void addEdge(u32 ip, u32 to) { if (g_setup.own && !g_ours && !g_setup.own->count(ip)) return; g_edges[{ip, to}]++; }

bool jcc(u8 op, u32 f, u32 ecx) {
    bool cf = f & 1, pf = f & 4, zf = f & 0x40, sf = f & 0x80, of = f & 0x800, r = false;
    switch ((op >> 1) & 7) { case 0: r = of; break; case 1: r = cf; break; case 2: r = zf; break; case 3: r = cf || zf; break; case 4: r = sf; break; case 5: r = pf; break; case 6: r = sf != of; break; case 7: r = zf || sf != of; break; }
    return (op & 1) ? !r : r;
}

void look(CONTEXT* c) {
    u32 ip = c->Eip; Op o; decode(c, ip, o); hde32s& h = o.h; u8 op = h.opcode, op2 = h.opcode2;
    if (h.flags & F_ERROR && !h.len) return;
    int sz = h.p_66 ? 2 : 4; u32 imm = (h.flags & F_IMM8) ? (u32)(int)(signed char)h.imm.imm8 : (h.flags & F_IMM16) ? h.imm.imm16 : h.imm.imm32;
    if (o.fs) o.mem = false;
    u32 mv = 0; int reg = h.modrm_reg, rm = h.modrm_rm;
    auto rd = [&](int size, bool flt = false) { noteRead(ip, o.ea, size, flt); safeRead(o.ea, size > 4 ? 4 : size, &mv); };
    auto storeTo = [&](const Origin& s) { if (o.mem && inStack(o.ea)) { if (s.ok) g_stk[o.ea] = s; else g_stk.erase(o.ea); } };
    auto r8o = [&](int r) -> Origin { if (r >= 4) return g_regH[r - 4]; Origin x = g_reg[r]; if (x.ok && !x.add) x.mask &= 0xFF; else if (x.ok) x.ok = x.mask <= 0xFF; return x; };
    if (op == 0x0F) {
        if (op2 >= 0x80 && op2 <= 0x8F) { u32 nx = ip + h.len; addEdge(ip, jcc(op2, c->EFlags, 0) ? nx + h.imm.imm32 : nx); g_pushRun = 0; return; }
        if (op2 == 0xB6 || op2 == 0xB7 || op2 == 0xBE || op2 == 0xBF) {
            int n = (op2 & 1) ? 2 : 1;
            if (o.mem) { rd(n); g_reg[reg] = loadOrigin(o.ea, n); } else { Origin x = n == 1 ? r8o(rm) : g_reg[rm]; if (x.ok && !x.add) x.mask &= n == 1 ? 0xFF : 0xFFFF; g_reg[reg] = x; }
            return;
        }
        bool f3 = h.p_rep == 0xF3, f2 = h.p_rep == 0xF2;
        if (op2 == 0x2E || op2 == 0x2F) {
            int n = h.p_66 ? 8 : 4; u32 a; memcpy(&a, c->ExtendedRegisters + 160 + 16 * reg, 4); Origin b;
            if (o.mem) { rd(n, true); b = loadOrigin(o.ea, 4); } else { memcpy(&mv, c->ExtendedRegisters + 160 + 16 * rm, 4); b = g_xmm[rm]; }
            if (n == 4) { noteCmp(ip, g_xmm[reg], mv, 'f'); noteCmp(ip, b, a, 'f'); }
            return;
        }
        if (op2 == 0x10 || op2 == 0x28 || op2 == 0x6F || op2 == 0x6E || op2 == 0x12 || op2 == 0x14 || op2 == 0x16 || (op2 >= 0x51 && op2 <= 0x5F) || op2 == 0x2A || op2 == 0x2C || op2 == 0x2D || op2 == 0xC2 || op2 == 0xC6 || op2 == 0x7E || op2 == 0xD6) {
            int n = f3 ? 4 : f2 ? 8 : (op2 == 0x6E || op2 == 0x2A) ? 4 : (op2 == 0x12 || op2 == 0x16) ? 8 : 16;
            if (op2 == 0x7E && f3) n = 8;
            if (op2 == 0xD6 || (op2 == 0x7E && !f3)) { if (o.mem) storeTo(Origin()); else if (op2 == 0x7E) g_reg[rm] = g_xmm[reg]; return; }
            if (o.mem) rd(n, op2 != 0x2A && op2 != 0x6E && op2 != 0x6F && op2 != 0x7E);
            Origin d; if ((op2 == 0x10 && f3) || op2 == 0x6E) d = o.mem ? loadOrigin(o.ea, 4) : op2 == 0x6E ? g_reg[rm] : g_xmm[rm];
            else if (op2 == 0x28 && !o.mem) d = g_xmm[rm];
            if (op2 == 0x2C || op2 == 0x2D) g_reg[reg] = Origin(); else g_xmm[reg] = d;
            return;
        }
        if (op2 == 0x11 || op2 == 0x29 || op2 == 0x7F || op2 == 0x13 || op2 == 0x17) { if (o.mem) storeTo(op2 == 0x11 && f3 ? g_xmm[reg] : Origin()); return; }
        if (op2 >= 0x40 && op2 <= 0x4F) { if (o.mem) { rd(sz); if (jcc(op2, c->EFlags, 0)) g_reg[reg] = loadOrigin(o.ea, sz); } else if (jcc(op2, c->EFlags, 0)) g_reg[reg] = g_reg[rm]; addEdge(ip, jcc(op2, c->EFlags, 0) ? 1 : 0); return; }
        if (op2 >= 0x90 && op2 <= 0x9F) { if (!o.mem) { if (rm < 4) g_reg[rm] = Origin(); else g_regH[rm - 4] = Origin(); } return; }
        if (o.mem && (h.flags & F_MODRM) && op2 != 0x1F && op2 != 0x18 && op2 != 0xAE) rd(sz);
        if ((h.flags & F_MODRM) && op2 != 0xA3 && op2 != 0xBA && op2 != 0xAB && op2 != 0xAE) g_reg[reg] = Origin();
        return;
    }
    if (op >= 0x70 && op <= 0x7F) { u32 nx = ip + h.len; addEdge(ip, jcc(op, c->EFlags, 0) ? nx + (int)(signed char)h.imm.imm8 : nx); g_pushRun = 0; return; }
    if (op >= 0xE0 && op <= 0xE3) return;
    if (op == 0xE8) { g_pushRun = 0; return; }
    if (op >= 0x50 && op <= 0x57) { g_pushRun++; u32 a = c->Esp - 4; Origin& s = g_reg[op & 7]; if (s.ok) g_stk[a] = s; else g_stk.erase(a); return; }
    if (op >= 0x58 && op <= 0x5F) { auto it = g_stk.find(c->Esp); Origin x; if (it != g_stk.end()) x = it->second; else if (isArg(c->Esp)) { x = loadOrigin(c->Esp, 4); } g_reg[op & 7] = x; return; }
    if (op == 0x68 || op == 0x6A) { g_pushRun++; g_stk.erase(c->Esp - 4); return; }
    if (op == 0xC2 || op == 0xC3) return;
    if (op >= 0xB8 && op <= 0xBF) { g_reg[op & 7] = Origin(); return; }
    if (op >= 0xB0 && op <= 0xB7) { if ((op & 7) < 4) g_reg[op & 3] = Origin(); else g_regH[op & 3] = Origin(); return; }
    if (op == 0xA1 || op == 0xA0) { u32 a; memcpy(&a, (void*)(ip + h.len - 4), 4); int n = op == 0xA0 ? 1 : sz; o.ea = a; if (!o.fs) { rd(n); g_reg[0] = loadOrigin(a, n); } return; }
    if (op == 0xA2 || op == 0xA3) return;
    if (op == 0xA8) { noteCmp(ip, r8o(0), h.imm.imm8, 't'); return; }
    if (op == 0xA9) { noteCmp(ip, g_reg[0], imm, 't'); return; }
    if (op == 0xA4 || op == 0xA5 || op == 0xAC || op == 0xAD || op == 0xA6 || op == 0xA7) { noteRead(ip, c->Esi, (op & 1) ? 4 : 1, false); if (op >= 0xA6 && op <= 0xA7) noteRead(ip, c->Edi, (op & 1) ? 4 : 1, false); return; }
    if (op < 0x40 && (op & 7) < 6) {                      // add or adc sbb and sub xor cmp
        int k = op >> 3, form = op & 7; u32 a, b; Origin oa, ob; bool byte = !(form & 1); int n = byte ? 1 : sz;
        u32 mk = n == 4 ? 0xFFFFFFFFu : n == 2 ? 0xFFFF : 0xFF;
        auto rmv = [&](u32& v, Origin& x) { if (o.mem) { rd(n); v = mv; x = loadOrigin(o.ea, n); } else { v = byte ? R8(c, rm) : *R(c, rm); x = byte ? r8o(rm) : g_reg[rm]; } };
        auto rgv = [&](u32& v, Origin& x) { v = byte ? R8(c, reg) : *R(c, reg); x = byte ? r8o(reg) : g_reg[reg]; };
        if (form < 2) { rmv(a, oa); rgv(b, ob); } else if (form < 4) { rgv(a, oa); rmv(b, ob); } else { a = byte ? R8(c, 0) : *R(c, 0); oa = byte ? r8o(0) : g_reg[0]; b = byte ? h.imm.imm8 : h.imm.imm32; }
        a &= mk; b &= mk;
        if (k == 7 || k == 5) { noteCmp(ip, oa, b, 'c'); noteCmp(ip, ob, a, 'c'); }
        if (k != 7) {                                      // the destination is no longer a plain copy
            Origin d; if (form >= 4 && oa.ok) { d = oa; if (k == 0) d.add += b; else if (k == 5) d.add -= b; else if (k == 4 && !d.add) d.mask &= b; else d.ok = false; }
            if (k == 0 && form < 4 && oa.ok != ob.ok) {   // pointer + plain number: remember where the pointer came from
                d = oa.ok ? oa : ob; d.add += oa.ok ? b : a; }
            if (form < 2) { if (!o.mem) { if (!byte) g_reg[rm] = d; } else storeTo(Origin()); } else if (!byte) g_reg[form < 4 ? reg : 0] = d;
        }
        return;
    }
    if (op >= 0x40 && op <= 0x4F) { Origin& d = g_reg[op & 7]; d.add += op < 0x48 ? 1 : -1; return; }
    if (op == 0x80 || op == 0x81 || op == 0x83) {
        bool byte = op == 0x80; int n = byte ? 1 : sz; u32 mk = n == 4 ? 0xFFFFFFFFu : n == 2 ? 0xFFFF : 0xFF; Origin x;
        if (o.mem) { rd(n); x = loadOrigin(o.ea, n); } else x = byte ? r8o(rm) : g_reg[rm];
        if (reg == 7 || reg == 5) noteCmp(ip, x, imm & mk, 'c');
        if (reg == 4) noteCmp(ip, x, imm & mk, 't');
        if (reg != 7 && !o.mem && !byte) { Origin& d = g_reg[rm]; if (reg == 0) d.add += imm; else if (reg == 5) d.add -= imm; else if (reg == 4 && !d.add) d.mask &= imm; else d.ok = false; if (rm == 4) g_pushRun = 0; }
        return;
    }
    if (op == 0x84 || op == 0x85) {
        bool byte = op == 0x84; Origin a = byte ? r8o(reg) : g_reg[reg]; u32 v = byte ? R8(c, reg) : *R(c, reg);
        if (o.mem) { rd(byte ? 1 : sz); noteCmp(ip, loadOrigin(o.ea, byte ? 1 : sz), v, 't'); }
        else if (rm == reg) noteCmp(ip, a, 0, 'c'); else noteCmp(ip, a, byte ? R8(c, rm) : *R(c, rm), 't');
        return;
    }
    if (op == 0x8A || op == 0x8B) {
        int n = op == 0x8A ? 1 : sz; Origin s;
        if (o.mem) { rd(n); s = loadOrigin(o.ea, n); } else s = n == 1 ? r8o(rm) : g_reg[rm];
        if (n == 1 && reg >= 4) g_regH[reg - 4] = s; else g_reg[reg] = s; return;
    }
    if (op == 0x88 || op == 0x89) { if (o.mem) storeTo(op == 0x89 ? g_reg[reg] : Origin()); else if (op == 0x89) g_reg[rm] = g_reg[reg]; else if (rm < 4) g_reg[rm] = r8o(reg); return; }
    if (op == 0x8D) { Origin d; if (o.baseReg >= 0) { d = g_reg[o.baseReg]; if (d.ok) d.add += o.ea - *R(c, o.baseReg); else if (o.idxReg >= 0) d = Origin(); } g_reg[reg] = d; return; }
    if (op == 0xC6 || op == 0xC7) { if (o.mem) storeTo(Origin()); else g_reg[rm] = Origin(); return; }
    if (op == 0xC0 || op == 0xC1 || op == 0xD0 || op == 0xD1 || op == 0xD2 || op == 0xD3) {
        int n = (op & 1) ? sz : 1; if (o.mem) { rd(n); return; } if (n == 1) { return; }
        int k = op == 0xC1 ? (h.imm.imm8 & 31) : op == 0xD1 ? 1 : -1; Origin& d = g_reg[rm];
        if (k > 0 && (reg == 5 || reg == 7) && !d.add && d.ok) { d.shift += (u8)k; d.mask >>= k; } else d.ok = false; return;
    }
    if (op == 0xF6 || op == 0xF7) {
        bool byte = op == 0xF6; int n = byte ? 1 : sz; Origin x; if (o.mem) { rd(n); x = loadOrigin(o.ea, n); } else x = byte ? r8o(rm) : g_reg[rm];
        if (reg < 2) noteCmp(ip, x, byte ? h.imm.imm8 : h.imm.imm32, 't'); else if (reg >= 4) { g_reg[0] = g_reg[2] = Origin(); } else if (!o.mem) g_reg[rm] = Origin(); return;
    }
    if (op == 0xFE || op == 0xFF) {
        if (o.mem) rd(op == 0xFE ? 1 : sz);
        if (op == 0xFF && (reg == 2 || reg == 4)) {
            g_callFrom = o.mem ? loadOrigin(o.ea, 4) : g_reg[rm];
            if (reg == 4) { u32 t = o.mem ? mv : *R(c, rm); addEdge(ip, t); }
            return;                                         // pushRun is read when the call lands
        }
        if (op == 0xFF && reg == 6) { g_pushRun++; Origin s = o.mem ? loadOrigin(o.ea, 4) : g_reg[rm]; if (s.ok) g_stk[c->Esp - 4] = s; else g_stk.erase(c->Esp - 4); }
        if (!o.mem && op == 0xFF && reg < 2) g_reg[rm].add += reg ? -1 : 1; return;
    }
    if (op == 0x69 || op == 0x6B) { if (o.mem) rd(sz); g_reg[reg] = Origin(); return; }
    if (op == 0x63) { if (o.mem) rd(sz); return; }
    if (op >= 0xD8 && op <= 0xDF) {
        int top = (c->FloatSave.StatusWord >> 11) & 7; bool empty = (c->FloatSave.TagWord & 0xFFFF) == 0xFFFF;
        bool load = o.mem && ((op == 0xD9 && (reg == 0 || reg == 5)) || (op == 0xDB && (reg == 0 || reg == 5)) || (op == 0xDD && reg == 0) || (op == 0xDF && (reg == 0 || reg == 5)));
        if (op == 0xD9 && !o.mem && h.modrm >= 0xE8 && h.modrm <= 0xEE) { g_st[(top - 1) & 7] = Origin(); return; }
        if (op == 0xD9 && !o.mem && reg == 0) { g_st[(top - 1) & 7] = g_st[(top + rm) & 7]; return; }
        bool ctl = o.mem && ((op == 0xD9 && reg == 7) || (op == 0xD9 && (reg == 4 || reg == 6)) || (op == 0xDD && reg == 7));
        if (ctl) return; if (op == 0xDF && !o.mem) return; if (op == 0xDB && !o.mem) return;
        if (empty && !load && !(op == 0xD9 && o.mem && reg == 5) && g_lastStub >= 0) {   // a value is taken from the empty float stack: the call we answered returns a float
            for (auto& s : g_stubs) if (s.second.idx == g_lastStub && !s.second.fp) { s.second.fp = true; g_run->retry = true; g_run->why = "float result"; }
        }
        if (o.mem) {
            int n = (op == 0xD8 || op == 0xD9 || op == 0xDA || op == 0xDB) ? 4 : (op == 0xDC || op == 0xDD) ? 8 : 2;
            bool store = (op == 0xD9 || op == 0xDD || op == 0xDB || op == 0xDF) && (reg == 1 || reg == 2 || reg == 3 || reg == 7);
            bool flt = op == 0xD8 || op == 0xD9 || op == 0xDC || op == 0xDD;
            if (store) { storeTo(n == 4 && op == 0xD9 ? g_st[top] : Origin()); return; }
            if (!(op == 0xD9 && reg == 5)) rd(n, flt);
            if (op == 0xD9 && reg == 0) g_st[(top - 1) & 7] = loadOrigin(o.ea, 4); else if (load) g_st[(top - 1) & 7] = Origin();
            if (op == 0xD8 && (reg == 2 || reg == 3)) {
                double s; u8* q = c->FloatSave.RegisterArea; __asm { mov eax, q
                    fld tbyte ptr [eax]
                    fstp s }
                noteCmp(ip, g_st[top], mv, 'f'); noteCmp(ip, loadOrigin(o.ea, 4), asU((float)s), 'f');
            } else if (op == 0xD8) g_st[top] = Origin();
        } else if ((op == 0xD8 || op == 0xDD || op == 0xDA) && (reg == 2 || reg == 3 || reg == 4 || reg == 5)) {
            double s, t; u8* q = c->FloatSave.RegisterArea; u8* p2 = q + 10 * rm; __asm { mov eax, q
                fld tbyte ptr [eax]
                fstp s
                mov eax, p2
                fld tbyte ptr [eax]
                fstp t }
            noteCmp(ip, g_st[top], asU((float)t), 'f'); noteCmp(ip, g_st[(top + rm) & 7], asU((float)s), 'f');
        } else g_st[top] = Origin();
        return;
    }
    if (o.mem) rd(sz);
}

// ---------------------------------------------------------------- learning
void stop(CONTEXT* c, const std::string& why, bool retry) { g_run->why = why; g_run->retry = retry; g_run->ok = false; c->Eip = (u32)&Bail; c->EFlags &= ~0x500u; }

bool usable(const Origin& o) { return o.ok && o.size == 4 && o.mask == 0xFFFFFFFFu && !o.shift && isLoc(o.addr) && !((o.addr & 3) && o.addr < RETLOC); }
bool teach(u32 loc, u8 role) {
    if (loc >= REGLOC) { int r = (loc - REGLOC) / 4; if (r != 1 || !g_setup.thisCall) { if (r == 4) return false; g_hidden.insert(r); } }
    u8& now = g_role[loc];
    if (g_case.profile == 9 && loc < RETLOC && !isArg(loc)) return false;
    if (now == role || now == R_FIXED) return false;
    if (now == R_PTR) return false;
    now = role; g_learned++;
    for (auto& o : g_case.ov) if (o.addr < loc + 4 && o.addr + o.size > loc) o.size = 0;   // the value tried there was no pointer
    return true;
}
bool learnPtr(CONTEXT* c, u32 fault) {
    Op o; decode(c, c->Eip, o);
    int regs[2] = {o.baseReg, o.idxReg}; u8 op = o.h.opcode;
    if (!o.mem && (op == 0xA4 || op == 0xA5 || op == 0xAC || op == 0xAD || op == 0xA6 || op == 0xA7 || op == 0xAA || op == 0xAB)) { regs[0] = 6; regs[1] = 7; }
    bool bu = o.baseReg >= 0 && usable(g_reg[o.baseReg]);
    if (regs[0] >= 0 && regs[0] != 4 && usable(g_reg[regs[0]]) && teach(g_reg[regs[0]].addr, R_PTR)) return true;
    if (regs[1] >= 0 && usable(g_reg[regs[1]]) && teach(g_reg[regs[1]].addr, bu ? R_SMALL : R_PTR)) return true;
    for (int r : regs) {                                    // the register is a changed copy: look for the read with that value
        if (r < 0 || r == 4) continue; u32 b = *R(c, r);
        // Equal value is only a guess at where the pointer came from. A null pointer equals every 0 and 0.0 that was read,
        // so a field known to hold a float is never taken, and a small value counts only when one single field had it.
        for (int pass = 0; pass < 2; pass++) {
            std::vector<u32> hit;
            for (size_t i = g_reads.size(), n = 0; i-- > 0 && n < 4000; n++) {
                Read& q = g_reads[i]; if (q.size != 4 || (q.addr & 3) || q.flt) continue;
                auto known = g_role.find(q.addr); u8 kr = known == g_role.end() ? (u8)R_NONE : known->second; if (kr == R_FLOAT || kr == R_PTR || kr == R_FIXED) continue;
                if (pass ? (b - q.val < OBJ && (q.val > 0x10000 || q.val == 0)) : b == q.val) { if (q.val > 0x10000) { if (teach(q.addr, R_PTR)) return true; } else if (std::find(hit.begin(), hit.end(), q.addr) == hit.end()) hit.push_back(q.addr); }
            }
            if (hit.size() == 1 && teach(hit[0], R_PTR)) return true;
        }
        for (int k = 0; k < 8; k++) { u32 l = REGLOC + 4 * k; if (k != 4 && ((u32*)&g_in)[k] == b && g_role[l] == R_NONE && teach(l, R_PTR)) return true; }
    }
    // an index that is too large: make the number read last a small one
    for (size_t i = g_reads.size(), n = 0; i-- > 0 && n < 40; n++) {
        Read& q = g_reads[i]; u32 l = q.addr & ~3u; u8 r = g_role[l];
        if (r == R_NONE && !q.flt && q.val > 16) { if (g_case.profile == 9) return false; g_role[l] = R_NONE; if (teach(l, R_SMALL)) return true; }
    }
    return false;
}

// a loop that goes on and on: the number it is compared with most often is a count, and counts are small
bool shortLoop() {
    std::map<u32, int> n; for (auto& m : g_cmps) if (m.kind == 'c' && usable(m.o)) { auto r = g_role.find(m.o.addr); if (r == g_role.end() || r->second == R_NONE) n[m.o.addr]++; }
    u32 best = 0; int bn = 50; for (auto& x : n) if (x.second > bn && LocValue(x.first, g_case) > 64) { bn = x.second; best = x.first; }
    return best && teach(best, R_SMALL);
}
void onCall(CONTEXT* c, u32 target) {
    bool known = false; int knownPop = 0;
    if (target >= TRAP && target < VSLOT) {            // harmless questions to Windows get an answer, like a virtual call
        static const std::map<std::string, int> ask = {{"TlsGetValue", 4}, {"GetCurrentThreadId", 0}, {"GetCurrentProcessId", 0}, {"GetTickCount", 0}, {"timeGetTime", 0}, {"GetLastError", 0}, {"SetLastError", 4}, {"TlsSetValue", 8}};
        u32 i = (target - TRAP) / 16; if (i < g_imports.size()) { auto it = ask.find(g_imports[i].substr(g_imports[i].find('!') + 1)); if (it != ask.end()) { known = true; knownPop = it->second; } }
    }
    if (target >= TRAP && target < VSLOT && !known) {
        u32 i = (target - TRAP) / 16; g_run->system = true;
        stop(c, "system call: " + (i < g_imports.size() ? g_imports[i] : std::string("?")), false); return;
    }
    if (!inArena(target) && !known && !(target >= VSLOT && target < TRAP + TRAP_SIZE)) {
        if (g_step && usable(g_callFrom) && teach(g_callFrom.addr, R_PTR)) { stop(c, "learned a function pointer", true); return; }
        char b[64]; sprintf_s(b, "jumped to 0x%08x", target); stop(c, b, false); return;
    }
    Stub& s = g_stubs[target]; if (!s.addr) { s.addr = target; s.idx = (int)g_stubs.size() - 1; }
    u32 ret = *(u32*)c->Esp; u8* q = (u8*)ret;
    if (known) { s.pop = s.guess = knownPop; s.confirmed = true; }
    if (s.pop < 0) {
        bool cd = false; if (readable(ret, 4)) cd = (q[0] == 0x83 && q[1] == 0xC4) || (q[0] == 0x81 && q[1] == 0xC4);
        s.guess = s.pop = cd ? 0 : (int)min(g_pushRun, 8u) * 4; s.confirmed = cd;
    }
    int n = g_stubCalls[target]++; if (n > 63) n = 63;
    u32 loc = RETLOC + s.idx * 256 + n * 4, v = LocValue(loc, g_case);
    Event e{target, c->Ecx, {}, s.pop / 4}; for (int i = 0; i < e.n && i < 8; i++) e.args[i] = ((u32*)c->Esp)[1 + i];
    g_run->ev.push_back(e);
    if (g_step) { g_reads.push_back({loc, v, c->Eip, 4, s.fp}); Origin x; x.ok = true; x.addr = loc; x.size = 4; g_reg[0] = x; g_reg[1] = g_reg[2] = Origin(); g_pushRun = 0; if (s.fp) g_st[(((c->FloatSave.StatusWord >> 11) & 7) - 1) & 7] = x; }
    g_lastStub = s.idx;
    if (s.fp && g_role[loc] == R_NONE) { g_role[loc] = R_FLOAT; g_newRole = true; g_learned++; v = LocValue(loc, g_case); }
    g_stubRet = ret; g_stubEax = v; g_stubF = asF(v); g_stubEcx = mix(loc, 77 + g_variant); g_stubEdx = mix(loc, 99 + g_variant);
    c->Esp += 4 + s.pop; c->Eip = s.fp ? (u32)&StubFp : (u32)&StubInt; if (g_step) c->EFlags |= 0x100u;
}

LONG WINAPI Crashed(EXCEPTION_POINTERS* p);
static bool g_traceOn = getenv("BENCH_TRACE") != nullptr; static u32 g_tr[64], g_tr2[64], g_trn; static HANDLE g_traceH;
bool isStep(DWORD code) { return code == EXCEPTION_SINGLE_STEP || code == 0x4000001E; }      // the second is its name for 32-bit code on 64-bit Windows
// after a wrong guess at how many arguments an answered call takes off the stack, the function would return to nowhere
// or set its stack pointer to nonsense; Windows then ends the process without asking anybody. Stop before that.
bool lost(CONTEXT* c) {
    const u8* q = (const u8*)c->Eip;
    if ((q[0] == 0x8B && q[1] == 0xE5) || q[0] == 0xC9) return !inStack(c->Ebp);
    if (q[0] != 0xC3 && q[0] != 0xC2) return false;
    if (!inStack(c->Esp)) return true;
    u32 r = *(u32*)c->Esp; if (r < IMG + 0x1010 || r >= g_dataLo) return false;      // our own return point, or it faults anyway
    const u8* b = (const u8*)r; if (!readable(r - 7, 8)) return true;
    if (b[-5] == 0xE8) return false;
    for (int n : {2, 3, 4, 6, 7}) if (b[-n] == 0xFF && ((b[-n + 1] >> 3) & 7) == 2) return false;
    return true;
}
bool invented(u32 loc) {
    if (g_case.profile == 9) return false;
    auto r = g_role.find(loc); if (r != g_role.end() && r->second == R_PTR) return false;
    if (!inData(loc)) return true;
    u32 v; memcpy(&v, &g_data[loc - g_dataLo], 4); return v == 0;
}
LONG CALLBACK Handler(EXCEPTION_POINTERS* p) {
    if (g_active && g_inHandler && !isStep(p->ExceptionRecord->ExceptionCode)) Crashed(p);        // our own bug, inside this handler: say so and stop
    if (!g_active) { if (!isStep(p->ExceptionRecord->ExceptionCode)) return EXCEPTION_CONTINUE_SEARCH; p->ContextRecord->EFlags &= ~0x100u; return EXCEPTION_CONTINUE_EXECUTION; }
    CONTEXT* c = p->ContextRecord; EXCEPTION_RECORD* e = p->ExceptionRecord;
    g_inHandler = 1;
    if (isStep(e->ExceptionCode)) {
        u32 ip = c->Eip;
        if (ip == (u32)&Ret) { c->EFlags &= ~0x100u; g_inHandler = 0; return EXCEPTION_CONTINUE_EXECUTION; }
        c->EFlags |= 0x100u;
        if (g_traceOn) { g_tr[g_trn++ & 63] = ip; g_tr2[(g_trn - 1) & 63] = c->Esp; if (!g_traceH) g_traceH = CreateFileA(getenv("BENCH_TRACE"), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr); if (HANDLE h = g_traceH) { DWORD w; char b[40]; int n = sprintf_s(b, "%08x %08x\n", ip, (u32)c->Esp); WriteFile(h, b, n, &w, nullptr); } }
        if (!(ip >= TRAP && ip < TRAP + TRAP_SIZE) && !inArena(ip) && ip != (u32)&StubInt && ip != (u32)&StubFp && !(ip > (u32)&StubInt && ip < (u32)&StubInt + 0x60)) {
            if (++g_steps > STEP_LIMIT) { if (shortLoop()) { stop(c, "learned a count", true); } else { g_run->timeout = true; stop(c, "runs too long", false); } }
            // the last instruction called or jumped through a value we made up, and that number happens to lie in real code
            else if (!g_ours && g_callFrom.ok && ip != g_cur && ip < g_dataLo && usable(g_callFrom) && invented(g_callFrom.addr) && teach(g_callFrom.addr, R_PTR)) stop(c, "learned a function pointer", true);
            else if ((ip >= IMG && ip < g_dataLo) || (g_ours && ip >= g_oursFrom && ip < g_oursTo)) { g_cur = ip; g_callFrom = Origin(); if (lost(c)) { stop(c, "loses its stack", false); g_inHandler = 0; return EXCEPTION_CONTINUE_EXECUTION; } look(c); if (g_run->retry) { std::string w = g_run->why; stop(c, w, true); } }
        }
        g_inHandler = 0; return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (e->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) {
        u32 kind = (u32)e->ExceptionInformation[0], f = (u32)e->ExceptionInformation[1];
        if (kind == 8 || f == c->Eip) onCall(c, c->Eip);
        else if (managed(f) && !g_live.count(f & ~0xFFFu)) makeLive(f & ~0xFFFu);
        else {
            char b[128]; sprintf_s(b, "%s 0x%08x at 0x%08x", kind ? "writes to" : "reads from", f, (u32)c->Eip);
            if (g_step && !g_ours && learnPtr(c, f)) stop(c, "learned a pointer", true); else stop(c, b, false);
        }
        g_inHandler = 0; return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (e->ExceptionCode == 0xE06D7363 || e->ExceptionCode == DBG_PRINTEXCEPTION_C) { g_inHandler = 0; stop(c, "throws", false); return EXCEPTION_CONTINUE_EXECUTION; }
    char b[96]; sprintf_s(b, "exception 0x%08lx at 0x%08x", e->ExceptionCode, (u32)c->Eip); stop(c, b, false);
    g_inHandler = 0; return EXCEPTION_CONTINUE_EXECUTION;
}
LONG WINAPI Crashed(EXCEPTION_POINTERS* p) {
    printf("{\"fatal\":\"bench_host itself crashed: 0x%08lx at 0x%08lx, address 0x%08lx, function 0x%08x\"}\n", p->ExceptionRecord->ExceptionCode, p->ContextRecord->Eip, p->ExceptionRecord->ExceptionInformation[1], g_setup.fn);
    fflush(stdout); TerminateProcess(GetCurrentProcess(), 4); return EXCEPTION_EXECUTE_HANDLER;
}
DWORD WINAPI Watchdog(void*) {
    for (;;) {
        Sleep(100);
        if (g_deadline && GetTickCount64() > g_deadline + 10000) { printf("{\"fatal\":\"bench_host itself crashed: ran far over its time in 0x%08x\"}\n", g_setup.fn); fflush(stdout); TerminateProcess(GetCurrentProcess(), 4); }
        DWORD t = g_started; static DWORD seen; static u64 cpu0;
        // the thread's own processor time, not the clock: on a busy PC a run may just be waiting for its turn
        FILETIME a, b, k, u; if (!t || !GetThreadTimes(g_mainThread, &a, &b, &k, &u)) continue;
        u64 cpu = (((u64)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((u64)u.dwHighDateTime << 32 | u.dwLowDateTime)) / 10000;
        if (t != seen) { seen = t; cpu0 = cpu; continue; }
        if (cpu - cpu0 < 3000) continue;
        SuspendThread(g_mainThread); CONTEXT c; c.ContextFlags = CONTEXT_CONTROL;
        if (g_active && !g_inHandler && g_started == t && GetThreadContext(g_mainThread, &c)) {
            HMODULE nt = GetModuleHandleA("ntdll.dll"); u32 lo = (u32)nt;
            if (!(c.Eip >= lo && c.Eip < lo + 0x200000)) { g_run->timeout = true; g_run->why = "runs too long"; g_run->ok = false; c.Eip = (u32)&Bail; c.EFlags &= ~0x500u; SetThreadContext(g_mainThread, &c); g_started = 0; }
        }
        ResumeThread(g_mainThread);
    }
}
}  // namespace

u32 LocValue(u32 a, const Case& c) { return withOv(a, base(a, c)); }
u32 Provide(u32 a, const Case& c) { u32 al = a & ~3u; u32 v = withOv(al, base(al, c)); if (a & 3) { u32 w = withOv(al + 4, base(al + 4, c)); v = (v >> (8 * (a & 3))) | (w << (32 - 8 * (a & 3))); } return v; }

std::string LocName(u32 a) {
    char b[64];
    if (a >= REGLOC) { static const char* n[] = {"eax", "this", "edx", "ebx", "esp", "ebp", "esi", "edi"}; return n[((a - REGLOC) / 4) & 7]; }
    if (a >= RETLOC) { u32 k = (a - RETLOC) / 256; for (auto& s : g_stubs) if (s.second.idx == (int)k) return "result of " + LocName(s.first) + "()"; return "result"; }
    if (inStack(a)) { sprintf_s(b, "arg%u", (a - ENTRY_ESP - 4) / 4); std::string r = b; if (a & 3) { sprintf_s(b, " byte %u", a & 3); r += b; } return r; }
    if (inArena(a)) {
        u32 n = (a - ARENA) / OBJ; int off = (int)((a - ARENA) % OBJ) - (int)OBJ_BASE;
        std::string r = n < g_objLoc.size() ? LocName(g_objLoc[n]) : std::string("?");
        if (r.find('+') != std::string::npos || r.find(' ') != std::string::npos) r = "[" + r + "]";
        sprintf_s(b, off < 0 ? "-0x%x" : "+0x%x", off < 0 ? -off : off); return r + b;
    }
    if (a >= VSLOT && a < TRAP + TRAP_SIZE) { sprintf_s(b, "virtual%u", (a - VSLOT) / 16); return b; }
    if (a >= TRAP && a < VSLOT && (a - TRAP) / 16 < g_imports.size()) return g_imports[(a - TRAP) / 16];
    sprintf_s(b, "0x%08x", a); return b;
}

void Reset() {
    DWORD old; for (u32 p : g_live) VirtualProtect((void*)p, 4096, PAGE_NOACCESS, &old);
    g_live.clear(); g_role.clear(); g_stubs.clear(); g_objOf.clear(); g_objLoc.clear(); g_objDepth.clear(); g_hidden.clear();
}

Run Exec(void* fn, const Case& cs, int variant, bool step, bool ours) {
    Run r; g_run = &r; g_case = cs; g_variant = variant; g_step = step; g_ours = ours;
    g_ovl.clear(); g_ovPages.clear();
    for (auto& o : cs.ov) for (int i = 0; i < o.size; i++) { g_ovl[o.addr + i] = (o.val >> (8 * i)) & 0xFF; g_ovPages.insert((o.addr + i) & ~0xFFFu); }
    if (g_live.size() > 6000) { r.why = "touches too much memory"; return r; }
    for (u32 p : g_live) pageContent(p, (u32*)p);
    // stack: a pattern that differs between variants, so a result that depends on it shows
    u32* sp = (u32*)(STK + 0x90000); for (u32 i = 0; i < 0x34000 / 4; i++) sp[i] = 0xCCCC0000u + variant * 0x01010101u + (i & 0xFF);
    u32* a = (u32*)ENTRY_ESP; a[0] = (u32)&Ret;
    for (int i = 0; i < MAXARG; i++) {
        u32 l = ENTRY_ESP + 4 + 4 * i, v = LocValue(l, cs); char k = i < 15 ? g_setup.args[i] : 0;
        if (g_setup.rec && i < 8 && !g_ovl.count(l)) v = g_setup.recArgs[i];
        if (g_setup.known && i >= (int)strlen(g_setup.args)) v = 0xBEEF0000u + variant * 0x10101 + i;   // not an argument: must not matter
        switch (k) { case 'c': v = (u32)(int)(signed char)v; break; case 'C': v &= 0xFF; break; case 's': v = (u32)(int)(short)v; break; case 'S': v &= 0xFFFF; break; case 'B': v = (v & 0xFF) ? 1 : 0; break; }
        a[1 + i] = v;
    }
    u32* gi = (u32*)&g_in;
    for (int k = 0; k < 8; k++) {
        u32 l = REGLOC + 4 * k; bool input = (k == 1 && (g_setup.thisCall || !g_setup.known)) || g_hidden.count(k);
        gi[k] = input ? LocValue(l, cs) : mix(0x1234 + k, 7919 * variant + 13) | 0x80000001u;
        if (k == 1 && g_setup.rec && !g_ovl.count(l)) gi[k] = g_setup.recEcx;
    }
    g_in.vSP = ENTRY_ESP; for (int i = 0; i < 32; i++) g_xm[i] = asU(1.0f + variant * 3 + i * 0.37f);
    g_target = (u32)fn; g_trap = step ? 0x302 : 0x202; g_cw = g_setup.fcw; g_mx = g_setup.mxcsr;
    if (step) {
        g_reads.clear(); g_cmps.clear(); g_edges.clear(); g_steps = 0; g_stk.clear();
        for (int k = 0; k < 8; k++) { g_reg[k] = Origin(); g_xmm[k] = Origin(); g_st[k] = Origin(); if (k != 4) { g_reg[k].ok = true; g_reg[k].addr = REGLOC + 4 * k; g_reg[k].size = 4; } }
        for (auto& x : g_regH) x = Origin();
    }
    g_stubCalls.clear(); g_lastStub = -1; g_pushRun = 0; g_callFrom = Origin();
    g_newRole = false; r.ok = true; g_started = GetTickCount() | 1; g_active = 1;
    Thunk();
    g_active = 0; g_started = 0;
    if (!r.ok) { for (size_t i = 0; i < g_case.ov.size(); i++) if (g_case.ov[i].size == 0) { r.bail.push_back((u32)i); } return r; }
    r.eax = g_out.vA; r.edx = g_out.vD; r.esp = g_out.vSP; r.ebx = g_out.vB; r.esi = g_out.vSI; r.edi = g_out.vDI; r.ebp = g_out.vBP;
    r.hasSt0 = (g_sw & 0x4500) != 0x4100; r.st0 = g_st0;       // fxam: C3=1 C0=1 -> empty
    if (r.ebx != g_in.vB || r.esi != g_in.vSI || r.edi != g_in.vDI || r.ebp != g_in.vBP) { r.ok = false; r.why = "does not restore its registers"; return r; }
    if (r.esp != ENTRY_ESP + 4 + (u32)g_setup.retN) { r.ok = false; char b[64]; sprintf_s(b, "leaves the stack off by %d bytes", (int)(r.esp - ENTRY_ESP - 4 - g_setup.retN)); r.why = b; return r; }
    if (g_newRole) { r.ok = false; r.retry = true; r.why = "learned a float"; return r; }     // memory was filled under other assumptions: once more
    static u32 want[1024];
    for (u32 p : g_live) {
        pageContent(p, want); const u32* now = (const u32*)p; if (!memcmp(want, now, 4096)) continue;
        for (u32 i = 0; i < 1024; i++) if (want[i] != now[i]) r.ch.push_back({p + 4 * i, want[i], now[i]});
    }
    return r;
}

// ---------------------------------------------------------------- the branches of a function, read from its bytes
void ScanFn(u32 entry, u32 lo, u32 hi, Scan& s, int depth) {
    std::vector<u32> todo{entry};
    while (!todo.empty()) {
        u32 a = todo.back(); todo.pop_back();
        while (a >= lo && a < hi && !s.ins.count(a) && s.ins.size() < 60000) {
            hde32s h; if (!hde32_disasm((void*)a, &h) || (h.flags & F_ERROR)) { s.weird = true; break; }
            s.ins.insert(a); u32 nx = a + h.len; u8 op = h.opcode;
            if (op >= 0xD8 && op <= 0xDF) s.x87 = true;
            if ((op >= 0x70 && op <= 0x7F) || (op == 0x0F && h.opcode2 >= 0x80 && h.opcode2 <= 0x8F)) {
                u32 t = nx + (op == 0x0F ? h.imm.imm32 : (u32)(int)(signed char)h.imm.imm8);
                s.outs.insert({a, t}); s.outs.insert({a, nx}); s.jumps++; todo.push_back(t);
            } else if (op == 0x0F && h.opcode2 >= 0x40 && h.opcode2 <= 0x4F) { s.outs.insert({a, 0}); s.outs.insert({a, 1}); s.jumps++; }
            else if (op == 0xE8) { u32 t = nx + h.imm.imm32; s.calls.insert(t); }
            else if (op == 0xEB || op == 0xE9) { u32 t = nx + (op == 0xE9 ? h.imm.imm32 : (u32)(int)(signed char)h.imm.imm8); if (t >= lo && t < hi) todo.push_back(t); else { s.calls.insert(t); if (depth < 6 && s.retN < 0 && t >= IMG + 0x1000 && t < g_dataLo) { Scan k; ScanFn(t, t, t + 0x8000, k, depth + 1); s.retN = k.retN; } } break; }
            else if (op == 0xC3) { if (s.retN < 0) s.retN = 0; break; }
            else if (op == 0xC2) { s.retN = h.imm.imm16; break; }
            else if (op == 0xCC) break;
            else if (op == 0xFF && h.modrm_reg == 4) {
                if (h.modrm_mod == 0 && h.modrm_rm == 4 && h.sib_base == 5 && h.sib_scale == 2 && h.disp.disp32 >= IMG && h.disp.disp32 < g_dataLo) {
                    u32 t = h.disp.disp32; std::set<u32> seen;
                    for (int i = 0; i < 512; i++) { u32 v = *(u32*)(t + 4 * i); if (v < lo || v >= hi || s.ins.count(t + 4 * i)) break; if (seen.insert(v).second) { s.outs.insert({a, v}); todo.push_back(v); } }
                    s.jumps++;
                }
                break;
            }
            a = nx;
        }
    }
}

void MachineInit(const char* exe, const char* state) {
    auto die = [](const char* w) { printf("{\"fatal\":\"%s (%lu)\"}\n", w, GetLastError()); fflush(stdout); ExitProcess(3); };
    HANDLE f = CreateFileA(exe, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) die("cannot open the exe");
    std::vector<u8> raw(GetFileSize(f, nullptr)); DWORD n; ReadFile(f, raw.data(), (DWORD)raw.size(), &n, nullptr); CloseHandle(f);
    auto* nt = (IMAGE_NT_HEADERS32*)(raw.data() + ((IMAGE_DOS_HEADER*)raw.data())->e_lfanew); auto* sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        u32 va = IMG + sec[i].VirtualAddress, vs = max(sec[i].Misc.VirtualSize, sec[i].SizeOfRawData), fs = min(sec[i].SizeOfRawData, vs);
        if (!memcmp(sec[i].Name, ".data", 6)) { g_dataLo = va; g_dataHi = va + ((sec[i].Misc.VirtualSize + 0xFFF) & ~0xFFFu); g_data.assign(g_dataHi - va, 0); memcpy(g_data.data(), raw.data() + sec[i].PointerToRawData, min(fs, sec[i].Misc.VirtualSize)); continue; }
        if (!memcmp(sec[i].Name, ".rsrc", 6)) continue;
        if (!VirtualAlloc((void*)va, vs, MEM_COMMIT, PAGE_READWRITE)) die("commit image");
        memcpy((void*)va, raw.data() + sec[i].PointerToRawData, fs);
    }
    auto* imp = (IMAGE_IMPORT_DESCRIPTOR*)(IMG + nt->OptionalHeader.DataDirectory[1].VirtualAddress);
    std::map<std::string, std::string> real = {{"InterlockedIncrement", ""}, {"InterlockedDecrement", ""}, {"InterlockedExchange", ""}, {"InterlockedCompareExchange", ""}, {"InterlockedExchangeAdd", ""}};
    static u8* nop4 = (u8*)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE); memcpy(nop4, "\xC2\x04\x00", 3);
    for (; imp->Name; imp++) {
        std::string dll = (char*)(IMG + imp->Name); u32* names = (u32*)(IMG + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk)); u32* iat = (u32*)(IMG + imp->FirstThunk);
        for (; *names; names++, iat++) {
            char b[16]; std::string nm; if (*names & 0x80000000u) { sprintf_s(b, "#%u", *names & 0xFFFF); nm = b; } else nm = (char*)(IMG + *names + 2);
            u32 v = TRAP + 16 * (u32)g_imports.size(); g_imports.push_back(dll + "!" + nm);
            if (nm == "EnterCriticalSection" || nm == "LeaveCriticalSection") v = (u32)nop4;
            else if (real.count(nm)) { u32 q = (u32)GetProcAddress(GetModuleHandleA("kernel32.dll"), nm.c_str()); if (q) v = q; }
            *iat = v;
        }
    }
    if (TRAP + 16 * (u32)g_imports.size() > VSLOT) die("too many imports");
    // Global objects such as the memory allocators get their real function table when the game starts. In the file they
    // have the abstract one, whose empty slots all lead to the runtime's crash routine (__purecall). Each empty slot
    // becomes an unknown virtual function of its own, answered like the others.
    { u32 n0 = 0; for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) if (!memcmp(sec[i].Name, ".rdata", 7))
        for (u32* q = (u32*)(IMG + sec[i].VirtualAddress), *e = q + sec[i].Misc.VirtualSize / 4; q < e; q++) if (*q == 0x01224E1D && VSLOT + 16 * n0 < TRAP + TRAP_SIZE) *q = VSLOT + 16 * n0++; }
    DWORD old;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        u32 va = IMG + sec[i].VirtualAddress, vs = max(sec[i].Misc.VirtualSize, sec[i].SizeOfRawData);
        if (!memcmp(sec[i].Name, ".text", 6)) VirtualProtect((void*)va, vs, PAGE_EXECUTE_READ, &old); else if (!memcmp(sec[i].Name, ".rdata", 7)) VirtualProtect((void*)va, vs, PAGE_READONLY, &old);
    }
    if (!VirtualAlloc((void*)STK, STK_SIZE, MEM_COMMIT, PAGE_READWRITE)) die("stack");
    if (state && *state) {
        g_stateFile = CreateFileA(state, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr); if (g_stateFile == INVALID_HANDLE_VALUE) die("cannot open the state file");
        u32 hd[4]; ReadFile(g_stateFile, hd, 16, &n, nullptr); if (hd[0] != 0x4E424C50) die("not a state file");
        std::vector<u32> tab(hd[1] * 2); ReadFile(g_stateFile, tab.data(), hd[1] * 8, &n, nullptr); u64 off = hd[2];
        for (u32 i = 0; i < hd[1]; i++) for (u32 p = 0; p < tab[2 * i + 1]; p += 4096, off += 4096) {
            u32 a = tab[2 * i] + p;
            if (inData(a)) { LARGE_INTEGER o; o.QuadPart = off; SetFilePointerEx(g_stateFile, o, nullptr, FILE_BEGIN); ReadFile(g_stateFile, &g_data[a - g_dataLo], min(4096u, g_dataHi - a), &n, nullptr); }
            else { MEMORY_BASIC_INFORMATION m; VirtualQuery((void*)a, &m, sizeof m); if (m.State == MEM_RESERVE && m.AllocationProtect == PAGE_NOACCESS) g_state[a] = {off}; else g_stateLost++; }      // NOACCESS: the launcher's; anything else is in use by this program itself
        }
        if (g_stateLost * 20 > g_state.size()) die("more than 5 % of the recorded memory does not fit into this process");
        g_setup.fcw = (u16)(hd[3] & 0xFFFF) ? (u16)(hd[3] & 0xFFFF) : 0x027F;
    }
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_mainThread, 0, FALSE, DUPLICATE_SAME_ACCESS);
    AddVectoredExceptionHandler(1, Handler); SetUnhandledExceptionFilter(Crashed); CreateThread(nullptr, 0, Watchdog, nullptr, 0, nullptr);
}
