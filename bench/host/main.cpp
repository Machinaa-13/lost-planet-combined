// bench_host: CHECK. For each function: find inputs that drive the original down every branch, run ours on the same
// inputs, compare the result, every changed byte of memory and every call that leaves the function through a pointer.
//   bench_host.exe --launch <exe> <state file or -> <job file>        (starts itself again with the memory reserved)
// Job file, one item per line:
//   ours <dll>                                    our functions (bench_reg.h)
//   rec <ecx> <arg0> ... <arg7>                   a recorded call, belongs to the next fn line (needs a state file)
//   fn <address> <size> <check|orig> <cases> <ms, upper limit> <seed> <accepted ulp>
// Answer: one JSON line per function. "orig" runs only the original (can CHECK handle it at all?).
#include "machine.h"
#include <chrono>

struct Entry { unsigned address; const char* name; void* entry; char ret; char args[16]; int thisCall; void* impl; };
static Entry* g_entries; static int g_nEntries; static u32 g_oursLo, g_oursHi, g_oursEnd;

struct Try { Case c; u32 addr = 0, v0 = 0, v1 = 0; u8 size = 0; };      // size 0: more than one value changed
struct Item { Case c; std::vector<Read> reads; std::vector<Cmp> cmps; bool rec = false; u32 ecx = 0, args[8] = {}; size_t det = 0; std::vector<Try> todo; bool made = false; std::set<Outcome> path; };
struct Diff { bool any = false, near_ = true; int ulp = 0; std::string text; };

static std::string esc(const std::string& s) { std::string r; for (char ch : s) { if (ch == '"' || ch == '\\') r += '\\'; if ((u8)ch < 32) { r += ' '; continue; } r += ch; } return r; }
static std::string hex(u32 v) { char b[16]; sprintf_s(b, "0x%08x", v); return b; }
static bool looksF(u32 v) { u32 e = (v >> 23) & 0xFF; return v == 0 || v == 0x80000000u || (e > 80 && e < 180); }
static std::string val(u32 v) { std::string r = hex(v); char b[48]; if (looksF(v) && (v & 0x7FFFFFFF)) { sprintf_s(b, " (%.9g)", asF(v)); r += b; } else if (nanInf(v) && v != 0xFFFFFFFF) r += (v & 0x7FFFFF) ? " (nan)" : " (inf)"; else if (v < 100000 || v > 0xFFFF0000) { sprintf_s(b, " (%d)", (int)v); r += b; } return r; }
static int ulps(u32 a, u32 b) { if (a == b) return 0; if (!looksF(a) || !looksF(b)) return 1 << 30; int x = (int)a, y = (int)b; if (x < 0) x = 0x80000000 - x; if (y < 0) y = 0x80000000 - y; long long d = (long long)x - y; if (d < 0) d = -d; return d > (1 << 30) ? 1 << 30 : (int)d; }

static void differ(Diff& d, const std::string& t, int u) { d.any = true; if (u >= 1 << 30 || u > 64) d.near_ = false; else d.ulp = max(d.ulp, u); if (d.text.size() < 3000) d.text += (d.text.empty() ? "\"" : ",\"") + esc(t) + "\""; }

static bool sameNan(u32 a, u32 b) { return a == b || (nanInf(a) && nanInf(b) && (a & 0x7FFFFF) && (b & 0x7FFFFF)); }
static Diff compare(const Run& a, const Run& b, char ret, bool exotic) {      // a original, b ours (or the original again)
    Diff d;
    if (!b.ok) { differ(d, "ours " + b.why + " (the original runs through)", 1 << 30); return d; }
    u32 mask = ret == 'b' ? 0xFF : ret == 'w' ? 0xFFFF : ret == 'd' || ret == 'q' ? 0xFFFFFFFF : 0;
    if ((a.eax & mask) != (b.eax & mask)) differ(d, "returns: game " + val(a.eax & mask) + ", ours " + val(b.eax & mask), 1 << 30);
    if (ret == 'q' && a.edx != b.edx) differ(d, "returns (upper half): game " + val(a.edx) + ", ours " + val(b.edx), 1 << 30);
    if (ret == 'f' || ret == 'D') {
        if (a.hasSt0 != b.hasSt0) differ(d, a.hasSt0 ? "ours returns no float" : "the game's function returns no float", 1 << 30);
        else if (ret == 'f') { u32 x = asU((float)a.st0), y = asU((float)b.st0); if (!(x == y || (exotic && sameNan(x, y)))) differ(d, "returns: game " + val(x) + ", ours " + val(y), ulps(x, y)); }
        else if (memcmp(&a.st0, &b.st0, 8)) { char t[96]; sprintf_s(t, "returns: game %.17g, ours %.17g", a.st0, b.st0); differ(d, t, ulps(asU((float)a.st0), asU((float)b.st0)) + 1); }
    }
    size_t i = 0, j = 0;
    while (i < a.ch.size() || j < b.ch.size()) {
        u32 x = i < a.ch.size() ? a.ch[i].addr : 0xFFFFFFFF, y = j < b.ch.size() ? b.ch[j].addr : 0xFFFFFFFF;
        if (x == y) { if (a.ch[i].after != b.ch[j].after && !(exotic && sameNan(a.ch[i].after, b.ch[j].after))) differ(d, LocName(x) + ": game writes " + val(a.ch[i].after) + ", ours " + val(b.ch[j].after) + ", before " + val(a.ch[i].before), ulps(a.ch[i].after, b.ch[j].after)); i++; j++; }
        else if (x < y) { differ(d, LocName(x) + ": game writes " + val(a.ch[i].after) + ", ours leaves " + val(a.ch[i].before), ulps(a.ch[i].after, a.ch[i].before)); i++; }
        else { differ(d, LocName(y) + ": game leaves " + val(b.ch[j].before) + ", ours writes " + val(b.ch[j].after), ulps(b.ch[j].after, b.ch[j].before)); j++; }
    }
    auto stk = [](u32 v) { return v >= STK && v < STK + STK_SIZE; };
    for (size_t k = 0; k < max(a.ev.size(), b.ev.size()); k++) {
        if (k >= a.ev.size()) { differ(d, "ours makes an extra call: " + LocName(b.ev[k].target) + "()", 1 << 30); break; }
        if (k >= b.ev.size()) { differ(d, "ours misses a call: " + LocName(a.ev[k].target) + "()", 1 << 30); break; }
        const Event &p = a.ev[k], &q = b.ev[k];
        if (p.target != q.target) { differ(d, "calls " + LocName(q.target) + "() instead of " + LocName(p.target) + "()", 1 << 30); break; }
        for (int n = 0; n < p.n && n < 8; n++) if (p.args[n] != q.args[n] && !(stk(p.args[n]) && stk(q.args[n]))) { char t[32]; sprintf_s(t, " argument %d", n); differ(d, "call " + LocName(p.target) + "()" + t + ": game " + val(p.args[n]) + ", ours " + val(q.args[n]), ulps(p.args[n], q.args[n])); }
        if (p.ecx != q.ecx && !(stk(p.ecx) && stk(q.ecx)) && p.ecx >= ARENA && p.ecx < ARENA + ARENA_SIZE) differ(d, "call " + LocName(p.target) + "(): game's this is " + val(p.ecx) + ", ours " + val(q.ecx), 1 << 30);
    }
    return d;
}

static u32 g_rnd = 1; static u32 rnd() { g_rnd = g_rnd * 1664525u + 1013904223u; return mix(g_rnd, 0x9E37); }

static void put(Case& c, u32 addr, int size, u32 v, bool exotic = false) {
    if (size > 4) size = 4;
    std::vector<Overlay> n; for (auto& o : c.ov) if (o.addr + o.size <= addr || o.addr >= addr + size) n.push_back(o); else if (o.addr < addr || o.addr + o.size > addr + size)
        for (int i = 0; i < o.size; i++) if (o.addr + i < addr || o.addr + i >= addr + size) n.push_back({o.addr + i, (o.val >> (8 * i)) & 0xFF, 1, o.exotic});
    n.push_back({addr, size == 4 ? v : v & ((1u << (8 * size)) - 1), (u8)size, exotic}); c.ov.swap(n);
}
static u32 getv(const Case& c, u32 addr, int size) { // value before the run, with this case's overlays
    u32 v = Provide(addr, c); for (auto& o : c.ov) for (int i = 0; i < o.size; i++) if (o.addr + i >= addr && o.addr + i < addr + 4) { int k = o.addr + i - addr; v = (v & ~(0xFFu << (8 * k))) | (((o.val >> (8 * i)) & 0xFF) << (8 * k)); }
    return size >= 4 ? v : v & ((1u << (8 * size)) - 1);
}
static void solve(Case& c, const Origin& o, u32 t) {
    u32 v = getv(c, o.addr, o.size); u32 want = (t - o.add) & o.mask; put(c, o.addr, o.size, (v & ~(o.mask << o.shift)) | (want << o.shift), o.size == 4 && nanInf(t) && g_role[o.addr] == R_FLOAT);
}
static u8 roleOf(u32 a) { auto it = g_role.find(a & ~3u); return it == g_role.end() ? (u8)R_NONE : it->second; }

static void plan(Item& it) {      // the systematic part: one change at a time
    it.made = true; std::set<u64> seen; auto add = [&](const Case& c, u32 a = 0, u8 s = 0, u32 v0 = 0, u32 v1 = 0) { it.todo.push_back({c, a, v0, v1, s}); };
    for (auto& m : it.cmps) {
        u64 k = ((u64)m.ip << 32) ^ mix(m.o.addr, m.target); if (!seen.insert(k).second || it.todo.size() > 6000) continue;
        if (m.kind == 't') { Case c = it.c; u32 cur = (getv(c, m.o.addr, m.o.size) >> m.o.shift) & m.o.mask; for (u32 v : {cur | m.target, cur & ~m.target, cur ^ (m.target & (0u - m.target))}) { c = it.c; solve(c, m.o, v + m.o.add); add(c); } }
        else if (m.kind == 'f') { for (u32 v : {m.target, asU(nextafterf(asF(m.target), 1e30f)), asU(nextafterf(asF(m.target), -1e30f)), asU(asF(m.target) + 1.f), asU(asF(m.target) - 1.f)}) { if (nanInf(v)) continue; Case c = it.c; solve(c, m.o, v); add(c); } }
        else for (int dv : {0, 1, -1}) { Case c = it.c; solve(c, m.o, m.target + dv); add(c); }
    }
    std::set<u32> locs;
    for (auto& r : it.reads) {
        if (!locs.insert(r.addr).second || it.todo.size() > 9000) continue; u8 role = roleOf(r.addr); u32 v = r.val;
        auto one = [&](u32 x, bool ex = false) { if (x == v) return; Case c = it.c; put(c, r.addr, r.size, x, ex); if (ex) add(c); else add(c, r.addr, r.size, v, x); };
        if (role == R_PTR) { one(0); continue; }
        if (role == R_FLOAT || r.flt) { one(0); one(asU(1.f)); one(asU(-1.f)); one(asU(-asF(v))); one(asU(asF(v) * 1.0001f)); one(asU(37.25f)); one(0x7FC00000u, true); one(0x7F800000u, true); continue; }
        u32 top = 1u << (8 * r.size - 1); one(0); one(1); one(v + 1); one(v - 1); one(0xFFFFFFFFu); one(top); one(v ^ top); one(2 + rnd() % 30); if (r.size == 4) { one(asU(12.5f)); }
    }
    // two structures with the same content, two pointers to the same thing
    std::map<u32, std::vector<const Read*>> objs; for (auto& r : it.reads) if (r.addr >= ARENA && r.addr < ARENA + ARENA_SIZE) objs[(r.addr - ARENA) / OBJ].push_back(&r);
    if (objs.size() <= 12) for (auto& a : objs) for (auto& b : objs) if (a.first != b.first) {
        Case c = it.c; for (auto* r : a.second) if (roleOf(r->addr) != R_PTR) put(c, r->addr + (b.first - a.first) * OBJ, r->size, r->val); add(c);
        for (int part = 0; part < 3; part++) { Case p = it.c; int n = 0; for (auto* r : a.second) if (roleOf(r->addr) != R_PTR && (n++ % 3) != part) put(p, r->addr + (b.first - a.first) * OBJ, r->size, r->val); add(p); }
    }
    std::vector<u32> pt; for (auto& r : it.reads) if (r.size == 4 && roleOf(r.addr) == R_PTR && std::find(pt.begin(), pt.end(), r.addr) == pt.end()) pt.push_back(r.addr);
    if (pt.size() <= 10) for (u32 a : pt) for (u32 b : pt) if (a != b) { Case c = it.c; put(c, a, 4, getv(it.c, b, 4)); add(c); }
}
static Case havoc(const Item& it) {
    Case c = it.c; if (rnd() % 5 == 0 && c.profile != 9) { c.seed = rnd(); }
    if (rnd() % 12 == 0 && c.profile != 9) c.profile = rnd() % 3;
    int n = 1 + rnd() % 5; if (it.reads.empty()) { c.seed = rnd(); return c; }
    while (n--) {
        if (!it.cmps.empty() && rnd() % 2) { auto& m = it.cmps[rnd() % it.cmps.size()]; u32 t = m.target; if (m.kind == 't') t = rnd() & 1 ? 0xFFFFFFFF : 0; else if (m.kind == 'c') t += (int)(rnd() % 5) - 2; else { t = asU(asF(t) + ((int)(rnd() % 3) - 1) * 0.5f); if (nanInf(t)) continue; } solve(c, m.o, t); continue; }
        auto& r = it.reads[rnd() % it.reads.size()]; u8 role = roleOf(r.addr);
        if (role == R_PTR) { if (rnd() % 4 == 0) put(c, r.addr, 4, 0); continue; }
        u32 v; if (role == R_FLOAT || r.flt) { auto& q = it.reads[rnd() % it.reads.size()]; v = rnd() % 3 == 0 && q.flt ? q.val : asU(((int)(rnd() % 20001) - 10000) / (float)(1 << (rnd() % 14))); }
        else v = rnd() % 3 ? rnd() % 40 : rnd() % 2 ? r.val ^ (1u << (rnd() % 32)) : rnd();
        if (r.size == 4 && nanInf(v)) v &= 0xFF7FFFFF; put(c, r.addr, r.size, v);
    }
    return c;
}

static void useRec(const Item* it) { g_setup.rec = it && it->rec; if (g_setup.rec) { g_setup.recEcx = it->ecx; memcpy(g_setup.recArgs, it->args, 32); } }

// run the original until nothing new has to be learned about its inputs
static Run original(Case& c, int& restarts) {
    static const int order[] = {0, -1, 1, -2, 2, -3, 3, -4, 4, -5, 5, -6, -7, -8, 6};
    for (int k = 0; k < 600; k++) {
        if (GetTickCount64() > g_deadline) { Run r; r.why = "ran out of time"; return r; }
        Run r = Exec((void*)g_setup.fn, c, 1, true, false); restarts++;
        for (size_t i = r.bail.size(); i-- > 0;) c.ov.erase(c.ov.begin() + r.bail[i]);
        if (r.ok) { for (auto& s : g_stubs) if (!s.second.confirmed) for (auto& e : r.ev) if (e.target == s.first) s.second.confirmed = true; return r; }
        if (r.retry) continue;
        // a call we answered ourselves: how many argument bytes does it take off the stack? try, the wrong guesses fail loudly
        bool again = false;
        if (!r.system) for (auto& s : g_stubs) {
            Stub& t = s.second; if (t.confirmed) continue; bool used = false; for (auto& e : r.ev) used |= e.target == s.first; if (!used) continue;
            while (++t.tried < 15) { int g = t.guess + order[t.tried] * 4; if (g >= 0 && g <= 40) { t.pop = g; again = true; for (int r : g_hidden) g_role.erase(REGLOC + 4 * r); g_hidden.clear(); break; } /* what the wrong guess taught about registers goes too */ }
            if (again) break; t.tried = 0; t.pop = t.guess;
        }
        if (!again) return r;
    }
    Run r; r.why = "its inputs could not be worked out"; return r;
}

static std::string inputs(const std::vector<Read>& rd, const Case& c) {
    std::string s; std::set<u32> seen; int n = 0;
    for (auto& r : rd) { if (!seen.insert(r.addr).second) continue; if (n++ >= 60) break; u32 v = r.val; std::string t = LocName(r.addr) + (r.size < 4 ? r.size == 1 ? " (byte)" : " (word)" : "") + " = " + (roleOf(r.addr) == R_PTR ? (v ? "-> [" + LocName(r.addr) + "]" : "null") : r.size < 4 ? hex(v) : val(v)); s += (s.empty() ? "\"" : ",\"") + esc(t) + "\""; }
    return s;
}
static std::string outs(const std::set<Outcome>& s, const std::map<Outcome, std::string>& why) {
    std::string r; int n = 0; for (auto& o : s) { if (n++ >= 60) break; auto w = why.find(o); r += (r.empty() ? "" : ",") + std::string("[\"") + hex(o.ip) + "\",\"" + hex(o.to) + "\",\"" + (w == why.end() ? "" : esc(w->second)) + "\"]"; } return r;
}

static void check(u32 fn, u32 size, bool cmp, int maxCases, int ms, u32 seed, int okUlp, const std::vector<Item>& recs, bool state) {
    auto t0 = std::chrono::steady_clock::now(); auto el = [&] { return (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count(); };
    g_deadline = GetTickCount64() + ms;
    Reset(); g_rnd = seed; Scan sc; ScanFn(fn, fn, fn + size, sc, 0);
    Entry* e = nullptr; for (int i = 0; i < g_nEntries; i++) if (g_entries[i].address == fn) e = &g_entries[i];
    u16 cw = g_setup.fcw; g_setup = Setup(); g_setup.fcw = cw; g_setup.fn = fn; g_setup.retN = sc.retN < 0 ? 0 : sc.retN; g_setup.own = &sc.ins; g_setup.known = e != nullptr; g_setup.thisCall = !e || e->thisCall;
    g_role[REGLOC + 4] = R_PTR;
    std::string verdict, why; char ret = 0; std::set<Outcome> oursAll, oursSeen;
    if (e) {
        strcpy_s(g_setup.args, e->args); ret = e->ret; int n = 0; for (char* q = e->args; *q; q++) n += *q == '2' ? 2 : 1;
        if (e->thisCall && n * 4 != g_setup.retN) { char b[160]; sprintf_s(b, "signature: ours takes %d bytes of arguments, the game's function removes %d", n * 4, g_setup.retN); verdict = "FAIL"; why = b; }
        for (int i = 0; e->args[i]; i++) { u32 l = ENTRY_ESP + 4 + 4 * i; if (e->args[i] == 'p') g_role[l] = R_PTR; else if (e->args[i] == 'f') g_role[l] = R_FLOAT; }
        std::set<u32> done; std::vector<u32> st{(u32)e->entry, (u32)e->impl};         // our branches, helper functions included
        for (int d = 0; d < 40 && !st.empty(); d++) { u32 a = st.back(); st.pop_back(); if (!done.insert(a).second || a < g_oursLo || a >= g_oursEnd) continue; Scan k; ScanFn(a, a > g_oursLo + 0x2000 ? a - 0x2000 : g_oursLo, min(a + 0x4000, g_oursHi), k, 9); if (k.ins.size() > 4000) continue; oursAll.insert(k.outs.begin(), k.outs.end()); for (u32 t : k.calls) st.push_back(t); }
        if (getenv("BENCH_DEBUG")) fprintf(stderr, "ours entry %p code %08x..%08x outs %zu fns %zu\n", e->entry, g_oursLo, g_oursHi, oursAll.size(), done.size());
    } else if (cmp) { verdict = "CANNOT"; why = "no rebuilt function is registered for this address"; }
    std::vector<Item> q; std::set<u64> cov; std::set<Outcome> seen; std::map<Outcome, std::string> blocked;
    int good = 0, invalid = 0, unstable = 0, restarts = 0, mism = 0, exo = 0, nearN = 0, maxUlp = 0, exoCases = 0; std::map<std::string, int> whys; std::set<u32> results; bool effect = false;
    std::string firstDiff, firstIn, exoDiff, exoIn; size_t firstReads = 1 << 30; bool late = false;

    bool onlyPath = false;                            // inside a border search: only which way the original goes
    std::set<Outcome> path; bool okRun = false;      // of the last trial: which way every branch went
    auto trial = [&](Case c, const Item* from) {
        okRun = false;
        useRec(from); Run a = original(c, restarts); bool ex = c.exotic();
        if (!a.ok) { invalid++; whys[a.why]++; for (auto& g : g_edges) if (!seen.count(g.first)) blocked[g.first] = a.why; return; }
        Item it; it.c = c; if (from) { it.rec = from->rec; it.ecx = from->ecx; memcpy(it.args, from->args, 32); }
        it.reads = g_reads; it.cmps = g_cmps; auto edges = g_edges; for (auto& g : edges) it.path.insert(g.first);
        for (auto& r : it.reads) if (r.flt && r.size == 4 && nanInf(r.val)) ex = true;
        if (onlyPath && !ex) { bool news = false; for (auto& g : edges) news |= !seen.count(g.first); if (!news) { good++; okRun = true; path = it.path; return; } }
        Run a2 = Exec((void*)fn, c, 2, false, false);
        Diff u = compare(a, a2, ret, true); if (u.any) { unstable++; whys["depends on something outside its inputs: " + u.text.substr(1, 120)]++; for (auto& g : edges) if (!seen.count(g.first)) blocked[g.first] = "result not repeatable"; return; }
        good++; if (ex) exoCases++; okRun = true; path = it.path;
        u32 h = 17; for (auto& x : a.ch) h = mix(h ^ x.addr, x.after); if (ret && ret != 'v') h = mix(h, ret == 'f' || ret == 'D' ? asU((float)a.st0) : ret == 'b' ? a.eax & 0xFF : ret == 'w' ? a.eax & 0xFFFF : a.eax); h = mix(h, (u32)a.ev.size()); results.insert(h);
        if (!a.ch.empty() || !a.ev.empty() || (ret && ret != 'v') || (!cmp && a.eax == a2.eax)) effect = true;      // eax alike from two different starts: it returns something
        bool fresh = false; for (auto& g : edges) { u32 n = g.second, b = n < 4 ? n : n < 8 ? 4 : n < 16 ? 5 : n < 32 ? 6 : n < 128 ? 7 : 8; if (cov.insert(((u64)g.first.ip << 32 ^ (u64)g.first.to << 4) ^ b).second) fresh = true; if (!ex) seen.insert(g.first); }
        if (cmp) {
            bool stepOurs = fresh || good < 40; Run b = Exec(e->entry, c, 3, stepOurs, true);
            if (stepOurs) { for (auto& g : g_edges) if (oursAll.count(g.first)) oursSeen.insert(g.first); it.cmps.insert(it.cmps.end(), g_cmps.begin(), g_cmps.end()); for (auto& r : g_reads) if (it.reads.size() < 60000) it.reads.push_back(r); }
            Diff d = compare(a, b, ret, ex);
            if (d.any) {
                if (ex) { if (!exo++) { exoDiff = d.text; exoIn = inputs(it.reads, c); } }
                else if (d.near_ && d.ulp <= okUlp) { nearN++; maxUlp = max(maxUlp, d.ulp); }
                else { mism++; if (d.near_) maxUlp = max(maxUlp, d.ulp); else maxUlp = 1 << 30; std::set<u32> k; for (auto& r : it.reads) k.insert(r.addr); if (k.size() < firstReads) { firstReads = k.size(); firstDiff = d.text; firstIn = inputs(it.reads, c); } }
            }
        }
        if ((fresh || good <= 6) && !ex && q.size() < 400) { if (it.reads.size() > 20000) it.reads.resize(20000); if (it.cmps.size() > 20000) it.cmps.resize(20000); q.push_back(it); }
    };
    // two values of one input send the function different ways: close in on the exact value where it flips and try its
    // neighbours. This is what tells < from <=, a slightly wrong limit, and float from double arithmetic.
    std::map<u32, int> atDone, walked; std::map<u64, int> pairDone; int borders = 0, planned = 0, tried = 0; int perJump = min(16, max(6, 600 / max(1, sc.jumps)));
    auto splitAt = [](const std::set<Outcome>& p, const std::set<Outcome>& r) { u32 at = 0; for (auto& o : p) if (!r.count(o)) { at = o.ip; break; } for (auto& o : r) if (!p.count(o)) { if (!at || o.ip < at) at = o.ip; break; } return at; };
    bool warm = true;                                 // first find out what the inputs are; the exact borders come after that
    auto border = [&](const Item& it, const Item* from, u32 addr, u8 size, u32 v0, u32 v1, const std::set<Outcome>& p1) {
        if (warm) return;
        u32 first = splitAt(it.path, p1); if (!first || atDone[first] >= perJump) return;
        u32 flips = 0; for (auto& o : it.path) if (!p1.count(o)) flips += mix(o.ip, o.to); for (auto& o : p1) if (!it.path.count(o)) flips += mix(o.to, o.ip);
        if (pairDone[((u64)flips << 32) | addr]++ >= 3) return;
        bool fl = roleOf(addr) == R_FLOAT && size == 4; long long sgn = 1LL << (8 * size - 1); Case base_ = it.c;
        auto ord = [&](u32 v) -> long long { if (fl) return (int)v < 0 ? -(long long)(v & 0x7FFFFFFF) : (long long)v; return size == 4 ? (long long)(int)v : (long long)v; };
        auto back = [&](long long o) -> u32 { if (fl) return o < 0 ? (u32)(-o) | 0x80000000u : (u32)o; return (u32)o; };
        auto go = [&](long long o) { u32 v = back(o); if (fl && nanInf(v)) return false; if (!fl && size < 4 && (o < 0 || o >= 2 * sgn)) return false; Case c = base_; put(c, addr, size, v); trial(c, from); return okRun; };
        long long lo, hi; std::set<Outcome> pl, ph;
        auto close = [&] { while ((hi - lo > 1 || lo - hi > 1) && el() < ms) { long long mid = lo + (hi - lo) / 2; onlyPath = true; bool ran = go(mid); onlyPath = false; if (!ran) return false; if (path == pl) lo = mid; else { hi = mid; ph = path; } } return true; };
        auto around = [&](int n) { for (int k = 1; k <= n && el() < ms; k++) { go(lo - (hi > lo ? k : -k)); go(hi + (hi > lo ? k : -k)); } };
        long long start = ord(v0), end = ord(v1); std::set<Outcome> ps = it.path; if (!go(start) || path != ps || !go(end) || path != p1) return;
        for (int seg = 0; seg < 5 && start != end && el() < ms; seg++) {      // there may be several borders between the two values
            base_ = it.c; lo = start; hi = end; pl = ps; ph = p1; if (!close()) return;
            u32 at = splitAt(pl, ph); borders++; atDone[at]++; go(lo); go(hi); around(6); long long next = hi; std::set<Outcome> pn = ph;
            // the same border with the other numbers moved a little (by less than the distance to the border): rounding in
            // sums and products only shows when several inputs count at once
            float dist = fl ? fabsf(asF(back(hi)) - asF(v0)) : 0; long long gap = ord(v0) - lo;
            if (fl && (gap > 256 || gap < -256) && dist > 0 && !nanInf(asU(dist)) && walked[at] < 4) {
                std::vector<u32> others; for (auto& r : it.reads) if (r.addr != addr && r.size == 4 && roleOf(r.addr) == R_FLOAT && std::find(others.begin(), others.end(), r.addr) == others.end()) others.push_back(r.addr);
                if (!others.empty()) walked[at]++;
                for (int round = 0; round < 24 && !others.empty() && el() < ms && mism < 200; round++) {
                    base_ = it.c; int n = 1 + rnd() % 2; while (n--) { u32 b = others[rnd() % others.size()]; float v = asF(getv(it.c, b, 4)) + dist * ((int)(rnd() % 1999) - 999) / 1000.f; if (!nanInf(asU(v))) put(base_, b, 4, asU(v)); }
                    lo = start; hi = end; if (!go(lo)) continue; pl = path; if (!go(hi) || path == pl) continue; ph = path; if (close()) { go(lo); go(hi); around(3); }
                }
            }
            if (pn == p1) break; start = next; ps = pn;
        }
    };
    if (verdict.empty()) {
        for (auto& r : recs) { if (el() > ms) break; trial(r.c, &r); }
        if (!state) for (int p : {0, 1, 2, 0, 0, 0, 0, 0}) { if (el() > ms) break; Case c; c.profile = p; c.seed = mix(seed, (u32)(good + invalid) * 31 + p + 1); trial(c, nullptr); }
        for (int k = 0; k < 40 && q.empty() && !state && el() < ms; k++) { Case c; c.seed = rnd(); trial(c, nullptr); }
        // one systematic change after the other for every interesting case, mixed with random ones; both feed the queue
        int extra = 0, rounds = 0, learnedAt = g_learned; bool again = false;
        while (!q.empty() && mism < 200) {
            if (el() >= ms || good + invalid >= maxCases) { late = true; break; }
            if (again || (!warm && g_learned != learnedAt && rounds < 4)) { again = false;             // the stored cases were made under older assumptions: run them again
                learnedAt = g_learned; rounds++; std::vector<Item> old; old.swap(q); cov.clear(); atDone.clear(); walked.clear(); pairDone.clear(); planned = tried = 0;
                for (auto& o : old) { if (el() >= ms) break; Item f; f.rec = o.rec; f.ecx = o.ecx; memcpy(f.args, o.args, 32); trial(o.c, &f); }
                if (q.empty()) q.swap(old);
            }
            // round robin: a little of every case's plan, so no interesting case waits behind a long list
            bool any = false;
            for (size_t i = 0; i < q.size() && el() < ms && mism < 200 && good + invalid < maxCases; i++) {
                if (!q[i].made) { plan(q[i]); planned += (int)q[i].todo.size(); }
                if (q[i].todo.empty()) continue; any = true; Item from; from.rec = q[i].rec; from.ecx = q[i].ecx; memcpy(from.args, q[i].args, 32);
                for (int k = 0; k < 60 && q[i].det < q[i].todo.size() && el() < ms && mism < 200; k++) {
                    Try t = q[i].todo[q[i].det++]; tried++; trial(t.c, &from);
                    if (t.size && okRun && path != q[i].path) { std::set<Outcome> p1 = path; Item base = q[i]; base.todo.clear(); border(base, &from, t.addr, t.size, t.v0, t.v1, p1); }
                    if (k % 4 == 3) { Item& r = q[rnd() % q.size()]; Item f2; f2.rec = r.rec; f2.ecx = r.ecx; memcpy(f2.args, r.args, 32); trial(havoc(r), &f2); }
                }
                if (q[i].det >= q[i].todo.size()) { std::vector<Try>().swap(q[i].todo); q[i].det = 0; }
            }
            if (any) continue; if (warm) { warm = false; again = true; continue; } if (!extra) extra = good + 400;
            if (good >= extra) break;
            Item& r = q[rnd() % q.size()]; Item f2; f2.rec = r.rec; f2.ecx = r.ecx; memcpy(f2.args, r.args, 32); trial(havoc(r), &f2);
        }
    }
    std::set<Outcome> missing; for (auto& o : sc.outs) if (!seen.count(o)) missing.insert(o); std::set<Outcome> oursMissing; for (auto& o : oursAll) if (!oursSeen.count(o)) oursMissing.insert(o);
    std::string worst; int wn = 0; for (auto& w : whys) if (w.second > wn) { wn = w.second; worst = w.first; }
    std::string hid; for (int r : g_hidden) hid += (hid.empty() ? "" : " ") + LocName(REGLOC + 4 * r);
    if (verdict.empty()) {
        if (mism) { verdict = maxUlp < (1 << 30) ? "NEAR" : "FAIL"; why = verdict == "NEAR" ? "float results differ in the last digits" : "behaves differently"; }
        else if (!hid.empty() && cmp) { verdict = "CANNOT"; why = "takes an argument in " + hid; }
        else if (good < 20) { verdict = "CANNOT"; why = late && worst.empty() ? "ran out of time" : good + invalid + unstable ? worst : "no input could be made"; }
        else if (unstable > good) { verdict = "CANNOT"; why = worst; }
        else if (!effect) { verdict = "CANNOT"; why = "no visible effect to compare"; }
        else if (!missing.empty()) { verdict = "PARTIAL"; why = "some branches never ran"; }
        else if (late) { verdict = "PARTIAL"; why = "every branch ran, but only " + std::to_string(planned ? 100 * tried / planned : 0) + " % of the planned inputs were tried (more with --cases)"; }
        else verdict = "PASS";
    }
    std::string wl; for (auto& w : whys) wl += (wl.empty() ? "\"" : ",\"") + esc(w.first) + "\":" + std::to_string(w.second);
    printf("{\"address\":\"%s\",\"mode\":\"%s\",\"verdict\":\"%s\",\"why\":\"%s\",\"cases\":%d,\"invalid\":%d,\"unstable\":%d,\"mismatches\":%d,\"near\":%d,\"ulp\":%d,\"exotic_cases\":%d,\"exotic_diffs\":%d,"
           "\"outcomes\":%d,\"outcomes_seen\":%d,\"ours_outcomes\":%d,\"ours_seen\":%d,\"results\":%d,\"steps_runs\":%d,\"ms\":%d,\"instructions\":%d,\"x87\":%d,\"hidden\":\"%s\",\"answered_calls\":%d,\"recorded\":%d,\"borders\":%d,\"planned\":%d,\"tried\":%d,"
           "\"missing\":[%s],\"ours_missing\":[%s],\"diff\":[%s],\"inputs\":[%s],\"exotic_diff\":[%s],\"exotic_inputs\":[%s],\"reasons\":{%s}}\n",
           hex(fn).c_str(), cmp ? "check" : "orig", verdict.c_str(), esc(why).c_str(), good, invalid, unstable, mism, nearN, maxUlp, exoCases, exo, (int)sc.outs.size(), (int)(sc.outs.size() - missing.size()), (int)oursAll.size(), (int)oursSeen.size(), (int)results.size(), restarts, el(), (int)sc.ins.size(), sc.x87, hid.c_str(), (int)g_stubs.size(), (int)recs.size(), borders, planned, tried,
           outs(missing, blocked).c_str(), outs(oursMissing, {}).c_str(), firstDiff.c_str(), firstIn.c_str(), exoDiff.c_str(), exoIn.c_str(), wl.c_str());
    fflush(stdout);
}

static int launch(int argc, char** argv) {       // reserve the game's addresses in the child before anything else gets them
    std::string cmd = std::string("\"") + argv[0] + "\" --run"; for (int i = 2; i < argc; i++) cmd += std::string(" \"") + argv[i] + "\"";
    std::vector<std::pair<u32, u32>> want{{IMG, IMG_END64K - IMG}, {STK, STK_SIZE}, {TRAP, TRAP_SIZE}, {ARENA, ARENA_SIZE}}; size_t must = want.size();
    if (argc > 3 && strcmp(argv[3], "-")) { FILE* f = nullptr; fopen_s(&f, argv[3], "rb"); if (f) { u32 hd[4]; fread(hd, 4, 4, f); std::vector<u32> t(hd[1] * 2); fread(t.data(), 8, hd[1], f); fclose(f);
        for (u32 i = 0; i < hd[1]; i++) { u32 lo = t[2 * i] & ~0xFFFFu, hi = (t[2 * i] + t[2 * i + 1] + 0xFFFF) & ~0xFFFFu; for (u32 a = lo; a < hi; a += 0x10000) { if (a >= IMG && a < IMG_END64K) continue; if (want.size() > must && want.back().first + want.back().second == a && want.back().second < 0x1000000) want.back().second += 0x10000; else if (want.size() == must || want.back().first + want.back().second <= a) want.push_back({a, 0x10000}); } } } }
    for (int tries = 0; tries < 60; tries++) {
        STARTUPINFOA si{sizeof si}; PROCESS_INFORMATION pi; std::vector<char> b(cmd.begin(), cmd.end()); b.push_back(0);
        si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE); si.hStdError = GetStdHandle(STD_ERROR_HANDLE); si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        if (!CreateProcessA(nullptr, b.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED | CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr, nullptr, &si, &pi)) { printf("{\"fatal\":\"CreateProcess %lu\"}\n", GetLastError()); return 3; }
        bool ok = true; for (size_t i = 0; i < want.size() && ok; i++) if (!VirtualAllocEx(pi.hProcess, (void*)want[i].first, want[i].second, MEM_RESERVE, PAGE_NOACCESS) && i < must) ok = false;
        if (!ok) { TerminateProcess(pi.hProcess, 1); CloseHandle(pi.hThread); CloseHandle(pi.hProcess); continue; }
        HANDLE job = CreateJobObjectA(nullptr, nullptr); JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{}; li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE; SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof li); AssignProcessToJobObject(job, pi.hProcess);
        ResumeThread(pi.hThread); WaitForSingleObject(pi.hProcess, INFINITE); DWORD rc = 0; GetExitCodeProcess(pi.hProcess, &rc); return (int)rc;
    }
    printf("{\"fatal\":\"the game's address range is taken in every try\"}\n"); return 3;
}

int main(int argc, char** argv) {
    if (argc >= 5 && !strcmp(argv[1], "--launch")) return launch(argc, argv);
    if (argc >= 3 && !strcmp(argv[1], "--list")) {          // address and implementation of every registered function, for COMPARE
        HMODULE m = LoadLibraryA(argv[2]); if (!m) return 3; Entry* e = (Entry*)GetProcAddress(m, "bench_entries"); int* n = (int*)GetProcAddress(m, "bench_count"); if (!e || !n) return 3;
        const u32 pref = 0x6D000000;
        for (int i = 0; i < *n; i++) printf("%08x %08x\n", e[i].address, (u32)e[i].impl - (u32)m + pref); return 0;
    }
    if (argc < 5 || strcmp(argv[1], "--run")) { printf("bench_host.exe --launch <exe> <state|-> <job file>\n"); return 2; }
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    bool state = strcmp(argv[3], "-") != 0; MachineInit(argv[2], state ? argv[3] : nullptr);
    FILE* f = nullptr; fopen_s(&f, argv[4], "r"); if (!f) { printf("{\"fatal\":\"job file\"}\n"); return 3; }
    char line[2048]; std::vector<Item> recs;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "ours ", 5)) {
            HMODULE m = LoadLibraryA(line + 5); if (!m) { printf("{\"fatal\":\"cannot load ours: %lu\"}\n", GetLastError()); fflush(stdout); return 3; }
            g_entries = (Entry*)GetProcAddress(m, "bench_entries"); int* n = (int*)GetProcAddress(m, "bench_count"); if (!g_entries || !n) { printf("{\"fatal\":\"not a bench dll\"}\n"); return 3; } g_nEntries = *n;
            auto* nt = (IMAGE_NT_HEADERS32*)((u8*)m + ((IMAGE_DOS_HEADER*)m)->e_lfanew); g_oursLo = (u32)m + nt->OptionalHeader.BaseOfCode; g_oursHi = g_oursLo + nt->OptionalHeader.SizeOfCode; g_oursEnd = (u32)GetProcAddress(m, "bench_code_end"); if (g_oursEnd < g_oursLo) g_oursEnd = g_oursHi; g_oursFrom = g_oursLo; g_oursTo = g_oursHi;
        } else if (!strncmp(line, "rec ", 4)) { Item it; it.rec = true; it.c.profile = state ? 9 : 0; char* p = line + 4; it.ecx = strtoul(p, &p, 16); for (auto& a : it.args) a = strtoul(p, &p, 16); recs.push_back(it); }
        else if (!strncmp(line, "fn ", 3)) { u32 a, s, sd; int ms, ul, mc; char mode[16]; if (sscanf_s(line + 3, "%x %u %15s %d %d %u %d", &a, &s, mode, (unsigned)sizeof mode, &mc, &ms, &sd, &ul) == 7) check(a, s, !strcmp(mode, "check"), mc, ms, sd, ul, recs, state); recs.clear(); }
    }
    return 0;
}
