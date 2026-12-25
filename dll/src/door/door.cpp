// Dev door: the pipe server and the commands. One request per line (JSON object, or a plain text command line),
// one JSON answer per line. Reads are answered at once from the pipe thread (guarded memory reads); everything that
// changes the game is a Job for the gatekeeper (gate.cpp), applied on the game thread at the safe point.
// Commands: notes\door.md (and "help").
#include "door_internal.h"
#include "../dev/warp.h"
#include "../dev/quickstart.h"
#include "../dev/freecam.h"  // Lens 2026-11-02
#include "../dev/shotcam.h"  // Lens 2026-11-02
#include "../dev/spawn.h"    // Armory 2026-11-02
#include "../dev/dig.h"      // Cache 2026-11-02: dig piles
#include "../dev/devroom.h"  // Lab 2026-11-03: the dev room, party off/on, spawn at pads
#include "../dev/frametimes.h"  // Smooth 2026-11-06: read frametimes / frametimes reset
#include "../dev/rdoc.h"  // Rig 2026-11-24: rdoc status|capture
#include "../dev/debugkit.h"  // DebugKit 2026-11-29: memory / faults / spikes / netlog
#include "../dev/construct.h"  // Forge1 2026-12-08: Construct (map editing mode)
#include <cmath>
#include "../rebuild/rebuild.h"
#include <sddl.h>
#include <cctype>

void ShotRequest(std::string* path, HANDLE done);  // shot.cpp: take a screenshot at the next Present
bool ShotCancel();
std::string ShotBurst(int n);  // Flake 2026-11-04: shot.cpp, "shot burst N"
bool ShotBurstBusy();

namespace door {

Json MissionCommand(const std::vector<std::string>& args, const std::string& agent);
Json CoopCommand(const std::vector<std::string>& args, const std::string& agent);  // coopdoor 2026-12-23: src\dev\coop.cpp  // Forge 2026-11-02: src\lp1\mission_door.cpp
Json LightsCommand(const std::vector<std::string>& args, const std::string& agent);  // Lumen2 2026-11-03: src\lp1\lp1_lights.cpp
Json InteriorCommand(const std::vector<std::string>& args, const std::string& agent);  // Lumen3 2026-11-06: src\lp1\lp1_interior.cpp
Json DemoFogCommand(const std::vector<std::string>& args, const std::string& agent);  // Fog 2026-11-24: src\lp1\lp1_demofog.cpp
Json DemoPostCommand(const std::vector<std::string>& args, const std::string& agent);  // Cine9 2026-12-02: src\lp1\lp1_demopost.cpp
Json ClothCommand(const std::vector<std::string>& args, const std::string& agent);  // Cine9 2026-12-02: src\lp1\lp1_cloth.cpp
Json FxCommand(const std::vector<std::string>& args, const std::string& agent);  // Flake 2026-11-04: src\lp1\lp1_fx.cpp
Json ZoneColorCommand(const std::vector<std::string>& args, const std::string& agent);
Json SnowFeelCommand(const std::vector<std::string>& args, const std::string& agent);  // SnowFeel 2026-11-28: src\lp1\lp1_snowfeel.cpp
Json FxTwinCommand(const std::vector<std::string>& args, const std::string& agent);  // Fx3 2026-12-02: src\lp1\lp1_fxtwin.cpp
Json AkTengCommand(const std::vector<std::string>& args, const std::string& agent);  // Dead4 2026-12-22: src\lp1\lp1_akteng.cpp
Json VsModelCommand(const std::vector<std::string>& args, const std::string& agent);  // VsModel2 2026-11-26: src\lp1\lp1_vsmodels.cpp  // Geo 2026-11-26: src\lp1\lp1_zonecolor.cpp
Json ClockCommand(const std::vector<std::string>& args, const std::string& agent, bool unsafe);  // Clock 2026-11-06: src\door\clock.cpp
Json MemWatchCommand(const std::vector<std::string>& args);  // Crash 2026-11-28: src\door\memwatch.cpp (hardware data watchpoints)
Json QuarantineCommand(const std::vector<std::string>& args);  // Crash 2026-11-28: src\dev\quarantine.cpp ([Dev] FreeQuarantine)
Json HeapGuardCommand(const std::vector<std::string>& args);  // Crash4 2026-12-03: src\dev\heapguard.cpp ([Dev] HeapGuard)
Json WhoCommand(const std::vector<std::string>& args);  // Tracer 2026-11-29: src\dev\tracer.cpp (who started a sound / effect)
Json ClockRead();                                                                    // Clock 2026-11-06
void ClockOnRelease(const std::string& agent, const std::string& area);             // Clock 2026-11-06
unsigned long long ClockNoteCommand(const std::string& agent, const std::string& line);  // Clock 2026-11-06: command ring
void ClockNoteResult(unsigned long long seq, const std::string& result);           // Clock 2026-11-06
// Probe 2026-11-06: src/door/probe.cpp (field-path reads, units filters + refs, events, fields-of)
bool ProbeIsPath(const std::string& name);                                          // Probe 2026-11-06
Json ProbeReadAnswer(const std::string& name);                                      // Probe 2026-11-06
bool ProbeWants(const std::string& cmd, const std::vector<std::string>& args, const Json& req);  // Probe 2026-11-06
Json ProbeCommand(const std::string& cmd, const std::vector<std::string>& args, const Json& req, const std::string& agent);  // Probe
void ProbeSafePoint();                                                              // Probe 2026-11-06
void ProbeNoteLog(const char* line);                                                // Probe 2026-11-06
Json RewindCommand(const std::string& cmd, const std::vector<std::string>& args, const std::string& agent);  // Rewind: src/door/rewind.cpp
void RewindSafePoint();
Json BugReportCommand(const std::vector<std::string>& args, const std::string& agent);  // Report 2026-11-29: src\dev\bugreport.cpp (bug report key)

namespace {

bool g_on;
std::string g_instance = "LP2";
std::wstring g_pipeName;

const char* kHelp =
    "read <field|@base+0xOFF:type|ini:Sec.Key|scene|player|camera|fps|party|status|fields|errors>; "
    "write <field|ini:Sec.Key|@addr> <value> [--unsafe]; teleport x y z; fly on|off; speed 0-3; cheat god|energy|notarget on|off; give <class|nick> [hand|ground]; spawn <class> [x y z] [manned] | list; freecam on|off|seed|pose px py pz tx ty tz [fov]|far N|read; "
    "warp lp1 <stage> | lp2 <ep> <ch> | table <file> | reload | cancel | status | levels; shot; "
    "rebuild list | rebuild <name|group> on|off; watch <addr|name> <seconds> [args=N] [this=BYTES] [max=N]; watches; watch-stop <id>; memwatch <addr> [1|2|4] [w|rw] [seconds] | off; quarantine [on [all|units]|off|sweep [heap|plant <ref>|unplant|last]]; heapguard [on|off]; "
    "who <0xaddr|u<ref>|BANK:REQ|efl <text>|last [n] [se|stream|fx]|voices|stats|events on|off>; watch ... [--if argN=<v>|ecx=|edx=|argN~text] [--stack N]; "  // Tracer 2026-11-29
    "claim <area> [seconds]; release <area|all>; claims; log [n] [agent]; undo <id>; undo-last [agent]; "
    "reload-module [path]; module; errors; status; ping; "
    "mission status|flags|zones|fire <h3|s5>|flag <kind> <no> <0|1|2>|clear|reload|on|off|die|restart|next|close|say <kind> <no>; "  // Forge 2026-11-02
    "dig [list] | dig once|out [range_cm]; "  // Cache 2026-11-02
    "lights units <class>|status|zone|...; "  // Lumen2 2026-11-03
    "interior [status]|force <0..1|off>|reload|raw on|off; "  // Lumen3 2026-11-06: LP1 filter inside interiors
    "demofog [status]|set <dtype> <ctype> <r> <g> <b> <dens> <start> <end> [render]|off|tune <name> <v>|reload; "  // Fog 2026-11-24: LP1 cut-scene fog
    "fx status|on|off|reload|spawn <efl> [x y z]; "  // Flake 2026-11-04
    "zonecolor [status]|at <x> <y> <z>|reload; "
    "snowfeel [status]|cover <0..255|auto>|rate <ticks>|reload; "  // SnowFeel 2026-11-28: snow on Wayne, kicked-up snow
    "vsmodel [status]|joints <unit addr|you>; "  // VsModel2 2026-11-26: LP1 VS models, joint dump  // Geo 2026-11-26: LP1 SceneBox effect colour per zone
    "time pause [all]|resume|step [N] [dt]|scale <0.05..8>|uncap on|off|read (freeze = pause, unfreeze = resume, slow <x> = scale); "  // Clock 2026-11-06
    "state save|load|diff <name>|list|hash|drop <name|all>; anim <ref|you> [status]|frame <f> [layer]|release|replay [speed]|scrub <from> <to> [speed]; rewind <s>|on|off|status; snapshot take|restore|status|drop ([Dev] FullSnapshot=1); "  // Rewind
    "read frametimes; frametimes reset; "  // Smooth 2026-11-06
    "read memory|faults|spikes|netlog; memory [log]; faults [test]; spikes [read N|test <ms>|reset|selftest [N]]; netlog [status|on|off|tail N]; debugkit; "  // DebugKit 2026-11-29
    "rdoc status|capture [name] [frames]; "  // Rig 2026-11-24 ([Dev] RenderDoc=1 copies)
    "read player.<field>|unit:<ref>.<field>|@g_<global>.<field>|@0xADDR:<Class>.<field> (-> follows pointers); fields-of <class|player|unit:ref> [filter]; "  // Probe 2026-11-06
    "units [--kind HVAOW|all] [--near M] [--class uEm*|uHuman] [--fields a,b] [--limit N] [--line N] [--dead]; events [since <seq>|seq] [--kind k1,k2*] [--match k=v] [--limit N]; probe status; "  // Probe 2026-11-06
    "dev room [preset]|light <preset>|pose <name> [m]|stand|clear|time pause|resume|<x>|weapon <class>|status; party off|on|status; warp dev [preset]";  // Lab 2026-11-03

Json Ok() { Json j = Json::Object(); j["ok"] = true; return j; }
Json Err(const std::string& e) { Json j = Json::Object(); j["ok"] = false; j["error"] = e; return j; }

std::string Narrow(const std::wstring& w) {
    char b[1024];
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, b, sizeof(b), nullptr, nullptr);
    return b;
}

Json Status() {
    Json j = Ok();
    j["instance"] = g_instance;
    j["version"] = LPC_VERSION;
    j["pid"] = (unsigned long)GetCurrentProcessId();
    j["game_dir"] = Narrow(g_gameDir);
    bool f;
    Json s = ReadComposite("scene", &f);
    j["scene"] = s.str("scene");
    j["area"] = s.str("area");
    j["warp"] = s.str("warp");
    j["render_fps"] = PresentRate();
    j["game_updates_per_s"] = SafePointRate();
    j["last_safe_point_s"] = LastSafePointAge();
    Json pos;
    std::string why;
    if (FieldRead("player.pos", pos, &why)) j["player_pos"] = pos;
    j["module"] = ModuleStatus();
    j["claims"] = Claims()["claims"];
    Json e = ErrorsJson();
    j["errors_last_60s"] = e["last_60s"];
    return j;
}

// ---------------------------------------------------------------- one request
Json Handle(const Json& req) {
    std::string cmd = Lower(req.str("cmd"));
    std::string agent = req.str("agent", "anon");
    std::vector<std::string> args;
    if (const Json* a = req.get("args"))
        for (auto& v : a->a) args.push_back(v.type == Json::Str ? v.s : v.dump());
    bool unsafe = req.flag("unsafe");
    std::string areaOverride = req.str("area");
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    auto joinFrom = [&](size_t i) {
        std::string s;
        for (size_t k = i; k < args.size(); k++) { if (k > i) s += " "; s += args[k]; }
        return s;
    };
    auto submit = [&](Job j) {
        j.agent = agent;
        if (!areaOverride.empty() && areaOverride != j.area) {
            // --area narrows a change to a finer area (lp1:s211); it never gets around a claim on the change's own area
            std::string holder;
            if (ClaimConflict(j.area, agent, &holder)) return Err("area '" + j.area + "' is claimed: " + holder);
            j.area = areaOverride;
        }
        return Submit(j);
    };

    if (cmd == "ping") { Json j = Ok(); j["instance"] = g_instance; return j; }
    if (cmd == "help") { Json j = Ok(); j["commands"] = kHelp; j["notes"] = "notes\\door.md"; return j; }
    if (cmd == "status") return Status();
    if (cmd == "errors") { Json j = ErrorsJson(); j["ok"] = true; return j; }
    if (cmd == "fields") { Json j = Ok(); j["fields"] = FieldsList(); return j; }

    if (cmd == "read" || cmd == "get") {
        std::string what = arg(0);
        if (what.empty()) return Err("read what? (door help)");
        if (what == "status") return Status();
        if (what == "fields") { Json j = Ok(); j["fields"] = FieldsList(); return j; }
        if (what == "errors") { Json j = ErrorsJson(); j["ok"] = true; return j; }
        if (what == "claims") return Claims();
        if (what == "module") { Json j = ModuleStatus(); j["ok"] = true; return j; }
        if (what == "time") return ClockRead();  // Clock 2026-11-06
        if (what == "frametimes") return FrameTimesRead();  // Smooth 2026-11-06 (dev\frametimes.cpp)
        if (what == "memory" || what == "faults" || what == "spikes" || what == "netlog")  // DebugKit 2026-11-29 (dev\debugkit.cpp)
            return DebugKitCommand(what, std::vector<std::string>(args.begin() + 1, args.end()));
        bool found;
        Json c = ReadComposite(Lower(what), &found);
        if (found) { c["ok"] = true; return c; }
        if (ProbeIsPath(what)) return ProbeReadAnswer(what);  // Probe 2026-11-06: by struct field name (LPC.types)
        Json v;
        std::string why;
        bool ok = (what.rfind("ini:", 0) == 0) ? IniRead(what, v, &why) : FieldRead(what, v, &why);
        if (!ok) return Err(why);
        Json j = Ok();
        j["name"] = what;
        j["value"] = v;
        return j;
    }

    if (cmd == "write" || cmd == "set") {
        std::string name = arg(0), value = joinFrom(1);
        if (name.empty() || value.empty()) return Err("write <field> <value>");
        Job j;
        std::string why;
        bool ok = (name.rfind("ini:", 0) == 0) ? IniWriteJob(name, value, j, &why) : FieldWriteJob(name, value, unsafe, j, &why);
        if (!ok) return Err(why);
        if (unsafe) j.desc = "unsafe";
        return submit(j);
    }

    if (cmd == "teleport" || cmd == "tp") {
        if (args.size() < 3) return Err("teleport x y z (centimetres; read player for the current position)");
        Job j;
        std::string why;
        if (!FieldWriteJob("player.pos", arg(0) + "," + arg(1) + "," + arg(2), unsafe, j, &why)) return Err(why);
        j.kind = "teleport";
        return submit(j);
    }
    if (cmd == "fly" || cmd == "speed") {
        Job j;
        std::string why;
        if (!FieldWriteJob(cmd == "fly" ? "dev.fly" : "dev.speed", arg(0), false, j, &why)) return Err(why);
        return submit(j);
    }
    if (cmd == "cheat") {  // cheat god|energy|notarget on|off (dev\cheats.cpp; notarget: Ghost 2026-11-06)
        if (arg(0) != "god" && arg(0) != "energy" && arg(0) != "notarget") return Err("cheat god|energy|notarget on|off, cheat god lp1");
        Job j;
        std::string why;
        // MissionDiff 2026-12-02: `cheat god lp1` = LP1's tour god (god + invulnerability timer: hits don't land)
        if (arg(0) == "god" && Lower(arg(1)) == "lp1") {
            if (!FieldWriteJob("cheat.godlp1", "1", false, j, &why)) return Err(why);
            return submit(j);
        }
        if (!FieldWriteJob("cheat." + arg(0), arg(1), false, j, &why)) return Err(why);
        return submit(j);
    }

    // Armory 2026-11-02 (dev\spawn.cpp, notes\engine\weapons.md / vital-suits.md): give <class|nick> [hand|ground];
    // spawn <class> [x y z] [manned] (default 6 m ahead of you, facing you); spawn list. Undo kills the unit.
    if (cmd == "give" || cmd == "spawn") {
        if (cmd == "spawn" && Lower(arg(0)) == "list") {
            Json j = Ok(), l = Json::Array();
            for (auto& c : SpawnChoices()) {
                Json e = Json::Object();
                e["class"] = c.cls; e["kind"] = std::string(1, c.kind); e["templates"] = c.templates; e["resident"] = c.resident;
                l.push(e);
            }
            j["choices"] = l;
            j["note"] = "kind H human, V VS, A Akrid/generator, O object, W weapon; list refreshes when the area changes";
            return j;
        }
        std::string cls = arg(0);
        if (cls.empty()) return Err("give <class|mg|shotgun|rifle|rocket|plasma|grenade> [hand|ground]; spawn <class> [x y z] [manned]; spawn list");
        bool give = cmd == "give", toHand = Lower(arg(1)) != "ground", manned = false, at = false;
        float xyz[3] = {};
        float aheadM = 6.f;  // Lab 2026-11-03: 'here' = 3 m
        if (!give) {
            for (size_t i = 1; i < args.size(); i++) if (Lower(args[i]) == "manned") manned = true;
            if (args.size() >= 4 && Lower(arg(1)) != "manned") {
                for (int i = 0; i < 3; i++) xyz[i] = (float)atof(arg(1 + i).c_str());
                at = true;
            } else if (args.size() >= 2 && Lower(arg(1)) != "manned" && !isdigit((unsigned char)arg(1)[0]) && arg(1)[0] != '-') {
                // Lab 2026-11-03: spawn <class> <pad|here> (pads: lpc\dev\devroom.txt, 'dev status')
                if (Lower(arg(1)) == "here") aheadM = 3.f;
                else if (DevRoomPad(arg(1), xyz)) at = true;
                else return Err("no pad '" + arg(1) + "' (dev status lists the dev room's pads; 'here' = 3 m ahead)");
            }
        }
        Job j;
        j.kind = cmd;
        j.area = give ? "player" : "spawn";
        j.target = cls;
        j.apply = [=](Applied& ap, std::string* why) -> Step {
            void *unit = nullptr, *ctrl = nullptr;
            std::string what;
            bool ok;
            if (give) ok = SpawnGiveNow(cls.c_str(), toHand, why, &unit, &what);
            else {
                float p[3] = {xyz[0], xyz[1], xyz[2]}, yaw = 0.f, ahead[3];
                if (SpawnAheadPos(at ? 0.f : aheadM, ahead, &yaw) && !at) memcpy(p, ahead, sizeof(p));  // Lab 2026-11-03: aheadM
                ok = SpawnUnitNow(cls.c_str(), p[0], p[1], p[2], yaw + 180.f, manned ? kSpawnManned : 0, why, &unit, &ctrl, &what);
                if (ok) DevRoomNoteSpawn(unit, ctrl);  // Lab 2026-11-03: for 'dev clear'
            }
            if (!ok) return Step::Failed;
            ap.oldv = "-";
            ap.newv = what;
            char b[64];
            _snprintf_s(b, _TRUNCATE, "%p", unit);
            ap.extra["unit"] = std::string(b);
            if (!give || !toHand)  // a weapon in your hands stays (drop it in game); everything else: undo = kill
                ap.undo = [unit, ctrl](std::string* w) { return SpawnKillNow(unit, ctrl, w); };
            return Step::Done;
        };
        return submit(j);
    }

    // Cache 2026-11-02 (dev\dig.cpp, notes\engine\weapons.md "Buried pickups / dig piles"): dig [list] = the snow
    // mounds, nearest first; dig once|out [range_cm] = dig the nearest one once / until the item is free (default
    // range 400 cm from your character; 0 = any distance). Not undoable (a dug-out mound is gone).
    if (cmd == "dig") {
        std::string sub = Lower(arg(0));
        float from[3] = {}, *pf = nullptr;
        if (DigUnitPos(PlayerUnit(), from)) pf = from;
        if (sub.empty() || sub == "list") {
            Json j = Ok(), l = Json::Array();
            for (auto& m : DigList(pf)) {
                Json e = Json::Object(), p = Json::Array();
                char b[32];
                _snprintf_s(b, _TRUNCATE, "%p", m.unit);
                e["unit"] = std::string(b);
                e["class"] = m.cls;
                for (int i = 0; i < 3; i++) p.push(Json((double)m.pos[i]));
                e["pos"] = p;
                e["life"] = (double)m.life;
                e["lifeMax"] = (double)m.lifeMax;
                e["rno"] = m.rno;
                e["item"] = m.itemCls;
                e["itemDigCnt"] = m.itemDigCnt;
                if (pf) e["dist"] = (double)m.dist;
                l.push(e);
            }
            j["mounds"] = l;
            return j;
        }
        if (sub != "once" && sub != "out") return Err("dig [list] | dig once|out [range_cm]");
        if (!pf) return Err("no player (not in gameplay)");
        bool all = sub == "out";
        float range = args.size() > 1 ? (float)atof(arg(1).c_str()) : 400.f;
        Job j;
        j.kind = "dig";
        j.area = "player";
        j.target = sub;
        j.apply = [=](Applied& ap, std::string* why) -> Step {
            float p[3] = {from[0], from[1], from[2]};
            std::string what;
            if (!DigNow(p, all, range, why, &what)) return Step::Failed;
            ap.oldv = "-";
            ap.newv = what;
            return Step::Done;
        };
        return submit(j);
    }
    if (cmd == "rdoc") return RdocCommand(args);  // Rig 2026-11-24: RenderDoc capture (src/dev/rdoc.cpp)
    if (DebugKitWants(cmd)) return DebugKitCommand(cmd, args);  // DebugKit 2026-11-29: memory, faults, spikes, netlog (dev\debugkit.cpp)
    if (cmd == "frametimes") return FrameTimesCommand(Lower(arg(0)));  // Smooth 2026-11-06: frametimes [read|reset]
    if (cmd == "state" || cmd == "anim" || cmd == "rewind" || cmd == "snapshot") return RewindCommand(cmd, args, agent);  // Rewind: save-states, anim, history
    if (cmd == "time") return ClockCommand(args, agent, unsafe);  // Clock 2026-11-06: time control (src\door\clock.cpp)
    if (cmd == "fx") return FxCommand(args, agent);  // Flake 2026-11-04: LP1 effects (src\lp1\lp1_fx.cpp)
    if (cmd == "vsmodel") return VsModelCommand(args, agent);  // VsModel2 2026-11-26: LP1 VS models (src\lp1\lp1_vsmodels.cpp)
    if (cmd == "snowfeel") return SnowFeelCommand(args, agent);  // SnowFeel 2026-11-28: src\lp1\lp1_snowfeel.cpp
    if (cmd == "fxtwin") return FxTwinCommand(args, agent);  // Fx3 2026-12-02: LP1 unit / weapon effects (src\lp1\lp1_fxtwin.cpp)
    if (cmd == "akteng") return AkTengCommand(args, agent);  // Dead4 2026-12-22: Akrid T-ENG drops (src\lp1\lp1_akteng.cpp)
    if (cmd == "zonecolor") return ZoneColorCommand(args, agent);  // Geo 2026-11-26: LP1 zone effect colour (src\lp1\lp1_zonecolor.cpp)
    if (cmd == "lights") return LightsCommand(args, agent);  // Lumen2 2026-11-03: LP1 look (src\lp1\lp1_lights.cpp)
    if (cmd == "demofog") return DemoFogCommand(args, agent);  // Fog 2026-11-24: LP1 cut-scene fog (src\lp1\lp1_demofog.cpp)
    if (cmd == "demopost") return DemoPostCommand(args, agent);  // Cine9 2026-12-02: LP1 cut-scene post filters (src\lp1\lp1_demopost.cpp)
    if (cmd == "cloth") return ClothCommand(args, agent);  // Cine9 2026-12-02: LP1 cut-scene cloth (src\lp1\lp1_cloth.cpp)
    if (cmd == "interior") return InteriorCommand(args, agent);  // Lumen3 2026-11-06: LP1 filter inside (src\lp1\lp1_interior.cpp)
    if (cmd == "mission") return MissionCommand(args, agent);
    if (cmd == "coop") return CoopCommand(args, agent);  // coopdoor 2026-12-23: System Link host / join between copies (src\dev\coop.cpp)  // Forge 2026-11-02: LP1 mission runtime (src\lp1\mission_door.cpp)
    if (cmd == "construct") return ConstructCommand(args, agent);  // Forge1 2026-12-08: src/dev/construct.cpp
    if (cmd == "cprofile") { Json CProfileCommand(const std::vector<std::string>&, const std::string&); return CProfileCommand(args, agent); }  // Forge9m 2026-12-22: src/dev/construct_profile.cpp
    if (cmd == "dev" || cmd == "party") return DevRoomCommand(cmd, args, agent);  // Lab 2026-11-03: src\dev\devroom.cpp
    if (ProbeWants(cmd, args, req)) return ProbeCommand(cmd, args, req, agent);  // Probe 2026-11-06: units filters, events, fields-of
    if (cmd == "units") { Json j = Ok(); j["units"] = ShotListUnits(); return j; }  // Lens 2026-11-02 (read-only)
    if (cmd == "hideclass") {  // Lens 2026-11-02: hideclass <MtClassName> on|off (skips its draw, vtable slot 9)
        std::string cls = arg(0), onoff = Lower(arg(1));
        if (cls.empty() || (onoff != "on" && onoff != "off")) return Err("hideclass <class> on|off");
        Job j;
        j.kind = "hideclass";
        j.area = "shot";
        j.target = cls;
        bool on = onoff == "on";
        j.apply = [cls, on](Applied& ap, std::string* why) -> Step {
            ap.oldv = on ? "drawn" : "hidden";
            if (!ShotHideClass(cls.c_str(), on, why)) return Step::Failed;
            ap.newv = on ? "hidden" : "drawn";
            ap.undo = [cls, on](std::string* w) { return ShotHideClass(cls.c_str(), !on, w); };
            return Step::Done;
        };
        return submit(j);
    }
    if (cmd == "freecam") {  // Lens 2026-11-02: devreecam.h (photo-mode core)
        std::string sub = Lower(arg(0));
        if (sub == "read" || sub.empty()) {
            FreeCamPose p = FreeCamGetPose();
            Json j = Ok();
            j["on"] = FreeCamOn();
            Json a = Json::Array(), b = Json::Array();
            for (int i = 0; i < 3; i++) { a.push(Json((double)p.pos[i])); b.push(Json((double)p.target[i])); }
            j["pos"] = a; j["target"] = b; j["fov"] = (double)p.fov;
            j["quakeHeld"] = (double)FreeCamQuakesHeld();   // Crumble6 2026-11-29: frames a camera shake was undone
            return j;
        }
        std::vector<float> v;
        for (size_t i = 1; i < args.size(); i++) v.push_back((float)atof(args[i].c_str()));
        if (sub == "pose" && v.size() < 6) return Err("freecam pose px py pz tx ty tz [fov]");
        if (sub == "far" && v.empty()) return Err("freecam far N (0 = the game's)");
        if (sub != "on" && sub != "off" && sub != "pose" && sub != "far" && sub != "seed")
            return Err("freecam on|off|seed|pose px py pz tx ty tz [fov]|far N|read");
        for (float x : v) if (!std::isfinite(x) || fabsf(x) > 1e7f) return Err("value out of range");
        Job j;
        j.kind = "freecam";
        j.area = "camera";
        j.target = joinFrom(0);
        j.apply = [sub, v](Applied& ap, std::string* why) -> Step {
            bool wasOn = FreeCamOn();
            FreeCamPose old = FreeCamGetPose();
            char b[160];
            _snprintf_s(b, _TRUNCATE, "%s %g,%g,%g -> %g,%g,%g fov %g", wasOn ? "on" : "off", old.pos[0], old.pos[1],
                        old.pos[2], old.target[0], old.target[1], old.target[2], old.fov);
            ap.oldv = b;
            if (sub == "on") { if (!wasOn) FreeCamSeedFromGame(); FreeCamSet(true); }
            else if (sub == "off") FreeCamSet(false);
            else if (sub == "seed") { if (!FreeCamSeedFromGame()) { *why = "no gameplay camera"; return Step::Failed; } }
            else if (sub == "far") FreeCamSetFar(v[0]);
            else FreeCamSetPose(&v[0], &v[3], v.size() > 6 ? v[6] : old.fov);
            FreeCamPose nw = FreeCamGetPose();
            _snprintf_s(b, _TRUNCATE, "%s %g,%g,%g -> %g,%g,%g fov %g", FreeCamOn() ? "on" : "off", nw.pos[0], nw.pos[1],
                        nw.pos[2], nw.target[0], nw.target[1], nw.target[2], nw.fov);
            ap.newv = b;
            ap.undo = [wasOn, old](std::string*) { FreeCamSetPose(old.pos, old.target, old.fov); FreeCamSet(wasOn); return true; };
            return Step::Done;
        };
        return submit(j);
    }

    if (cmd == "warp") {
        std::string sub = Lower(arg(0));
        if (sub == "status" || sub.empty()) {
            std::string t;
            WarpState s = WarpStatus(&t);
            static const char* names[] = {"idle", "menus", "loading", "done", "failed"};
            Json j = Ok();
            j["state"] = names[(int)s];
            j["text"] = t;
            j["scene"] = CurrentScene();
            WarpLp2Info l2 = WarpLp2();  // WarpSafe 2026-11-30: LP2 changing area -> warps are held (door.py wait settled)
            j["lp2busy"] = l2.busy || l2.settling;
            j["lp2"] = l2.why;
            j["held"] = l2.held;
            j["queued"] = l2.queued;
            if (l2.held) j["held_s"] = l2.heldSeconds;
            j["pending_s"] = l2.pendingSeconds;   // Warp2 2026-12-03: sArea +0x3828 set this long without the switch running
            j["stuck"] = l2.stuck;                // watchdog checks that found it stuck (0 = fine)
            j["stuck_total"] = l2.stuckTotal;     // all stuck checks since the start
            j["pause_rescues"] = l2.pauseRescues; // pending switches the watchdog freed from a pause (not ours: ours is never held over one)
            j["paused"] = l2.paused;              // LP2's pause (STA_PAUSE_NOW): sArea's update and so the switch wait for it
            return j;
        }
        if (sub == "levels") {
            Json list = Json::Array();
            for (auto& l : WarpLevels(req.flag("tests"))) {
                Json e = Json::Object();
                e["label"] = l.label;
                if (l.lp1Stage) e["lp1"] = l.lp1Stage; else { e["episode"] = l.episode; e["chapter"] = l.chapter; }
                if (!l.table.empty()) e["table"] = l.table;
                list.push(e);
            }
            Json j = Ok();
            j["levels"] = list;
            return j;
        }
        Job j;
        j.kind = "warp";
        j.area = "level";
        j.target = joinFrom(0);
        std::vector<std::string> a = args;
        j.apply = [a](Applied& ap, std::string* why) -> Step {
            std::string sub = Lower(a.size() ? a[0] : "");
            std::string before;
            WarpStatus(&before);
            ap.oldv = std::string(CurrentArea()) + (Lp1CurrentTable().empty() ? "" : " " + Lp1CurrentTable());
            ap.watchSeconds = 0;  // a level load logs plenty; the warp's own state says if it worked
            bool ok = false;
            if (sub == "lp1" && a.size() >= 2) ok = WarpToLp1(atoi(a[1].c_str()), why);
            else if (sub == "lp2" && a.size() >= 3) ok = WarpToLp2(atoi(a[1].c_str()), atoi(a[2].c_str()), why);
            else if (sub == "table" && a.size() >= 2) ok = WarpToLp1Table(a[1], why);
            else if (sub == "reload") ok = WarpReload(why);
            else if (sub == "dev") ok = DevRoomWarp(a.size() >= 2 ? a[1] : "", why);  // Lab 2026-11-03: the dev room
            else if (sub == "cancel") { WarpCancel(); ok = true; }
            else if (sub == "keys") {   // Turbo3 2026-12-24: warp keys RETURN 2, DOWN 0.5 ... (quickstart.cpp's script; tests)
                std::string t;
                for (size_t i = 1; i < a.size(); i++) t += (i > 1 ? " " : "") + a[i];
                ok = QuickStartKeys(t, why);
            }
            else if (sub == "title") ok = WarpTitle(why);   // Turbo3 2026-12-24: out of the campaign menus
            else *why = "warp lp1 <stage> | lp2 <ep> <ch> | table <file> | dev [preset] | title | keys <script> | reload | cancel | status | levels";
            if (!ok) return Step::Failed;
            ap.newv = "requested (door warp status)";
            return Step::Done;
        };
        return submit(j);
    }

    if ((cmd == "shot" || cmd == "screenshot") && args.size() >= 1 && Lower(args[0]) == "burst") {  // Flake 2026-11-04
        int n = args.size() >= 2 ? atoi(args[1].c_str()) : 12;
        std::string tag = ShotBurst(n);
        if (tag.empty()) return Err("a burst is already running (or N < 1)");
        for (int i = 0; i < 1000 && ShotBurstBusy(); i++) Sleep(10);
        Json j = Ok();
        j["files"] = Narrow(g_gameDir) + "\\shots\\" + tag + "_NN.png";
        j["frames"] = (double)n;
        j["note"] = "one capture per consecutive Present; PNGs are written by worker threads (allow ~1 s)";
        return j;
    }
    if (cmd == "report") return BugReportCommand(args, agent);  // Report 2026-11-29: report [key|type <text>|enter|esc|status|now [note]]
    if (cmd == "shot" || cmd == "screenshot") {
        std::string path;
        HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        ShotRequest(&path, done);
        DWORD w = WaitForSingleObject(done, 10000);
        if (w != WAIT_OBJECT_0 && !ShotCancel()) w = WaitForSingleObject(done, INFINITE);  // Present has it: let it finish
        CloseHandle(done);
        if (w != WAIT_OBJECT_0) return Err("no Present within 10 s (minimised? overlay hook not installed?)");
        if (path.empty()) return Err("capture failed (LPC.log has the reason)");
        Json j = Ok();
        j["file"] = Narrow(g_gameDir) + "\\shots\\" + path;
        j["note"] = "PNG is written by a worker thread; the file appears, complete, about 0.5 s after this answer";
        return j;
    }

    if (cmd == "rebuild") {
        std::string sub = arg(0);
        if (sub.empty() || Lower(sub) == "list") {
            Json j = Ok();
            Json list = Json::Array();
            std::vector<rb::SwitchInfo> v = rb::Switches();
            for (auto& s : v) {
                Json e = Json::Object();
                e["name"] = s.name;
                char b[16];
                _snprintf_s(b, _TRUNCATE, "0x%08lX", s.address);
                e["address"] = b;
                e["group"] = s.group;
                e["use"] = s.use;
                e["verify"] = s.verify;
                e["hooked"] = s.hooked;
                list.push(e);
            }
            j["functions"] = list;
            if (v.empty()) j["note"] = "no rebuilt functions registered (split build: is lpc_game.dll loaded?)";
            return j;
        }
        std::string state = Lower(arg(1));
        if (state != "on" && state != "off" && state != "1" && state != "0") return Err("rebuild <name|group> on|off");
        bool use = state == "on" || state == "1";
        Job j;
        j.kind = "rebuild";
        j.target = sub;
        j.area = "rebuild:" + sub;
        j.apply = [sub, use](Applied& a, std::string* why) -> Step {
            std::string before;
            if (!rb::Switch(sub.c_str(), use, &before, why)) return Step::Failed;
            a.oldv = before;
            a.newv = use ? "on" : "off";
            a.watchSeconds = 8.0;
            a.undo = [sub, before](std::string* why) {
                std::string ignored;
                bool any = false;
                // restore each function's previous state ("name=1,name=0")
                size_t p = 0;
                while (p < before.size()) {
                    size_t c = before.find(',', p);
                    if (c == std::string::npos) c = before.size();
                    std::string item = before.substr(p, c - p);
                    size_t eq = item.find('=');
                    if (eq != std::string::npos) any |= rb::Switch(item.substr(0, eq).c_str(), item[eq + 1] == '1', &ignored, why);
                    p = c + 1;
                }
                return any || before.empty();
            };
            return Step::Done;
        };
        return submit(j);
    }

    if (cmd == "watch") {
        std::string why;
        Json r = WatchStart(agent, req, &why);
        if (!why.empty()) return Err(why);
        return r;
    }
    if (cmd == "quarantine") return QuarantineCommand(args);  // Crash 2026-11-28: freed units held back, stale writes logged
    if (cmd == "heapguard") return HeapGuardCommand(args);  // Crash4 2026-12-03: live check for overwritten joint / cEfcMotSync vtables
    if (cmd == "who") return WhoCommand(args);  // Tracer 2026-11-29: who started a sound / effect (src\dev\tracer.cpp)
    if (cmd == "memwatch") return MemWatchCommand(args);  // Crash 2026-11-28: DR0..DR3 data watchpoints on every thread
    if (cmd == "watches") { Json j = Ok(); j["watches"] = WatchList(); return j; }
    if (cmd == "watch-stop") return WatchStop(atoi(arg(0).c_str()));

    if (cmd == "claim") return Claim(agent, arg(0), args.size() > 1 ? atof(arg(1).c_str()) : 600);
    if (cmd == "release") { ClockOnRelease(agent, arg(0).empty() ? "all" : arg(0)); return Release(agent, arg(0).empty() ? "all" : arg(0)); }  // Clock 2026-11-06
    if (cmd == "claims") return Claims();
    if (cmd == "log") return LogTail(args.size() ? atoi(arg(0).c_str()) : 20, arg(1));
    if (cmd == "undo") {
        if (arg(0).empty()) return Err("undo <id> (door log shows the ids)");
        return Undo(atoi(arg(0).c_str()), agent, req.flag("force"));
    }
    if (cmd == "undo-last") return UndoLast(agent, arg(0).empty() ? agent : arg(0));

    if (cmd == "reload-module") {
        std::string why;
        Json r = ModuleReload(agent, arg(0), &why);
        if (!why.empty() && !r.get("ok")) return Err(why);
        return r;
    }
    if (cmd == "module") { Json j = ModuleStatus(); j["ok"] = true; return j; }

    return Err("unknown command '" + cmd + "' (door help)");
}

// "warp lp1 104" -> {"cmd":"warp","args":["lp1","104"]}; "--agent x", "--unsafe", "--area a" understood
Json FromText(const std::string& line, const std::string& defaultAgent) {
    Json j = Json::Object();
    std::vector<std::string> w = Split(line);
    Json args = Json::Array();
    j["agent"] = defaultAgent;
    for (size_t i = 0; i < w.size(); i++) {
        if (i == 0) { j["cmd"] = w[0]; continue; }
        if (w[i] == "--unsafe") { j["unsafe"] = true; continue; }
        if (w[i] == "--force") { j["force"] = true; continue; }
        if ((w[i] == "--agent" || w[i] == "--area") && i + 1 < w.size()) { j[w[i].substr(2)] = w[i + 1]; i++; continue; }
        size_t eq = w[i].find('=');
        if (w[i].rfind("--", 0) == 0 && eq != std::string::npos) { j[w[i].substr(2, eq - 2)] = w[i].substr(eq + 1); continue; }
        args.push(w[i]);
    }
    j["args"] = args;
    return j;
}

std::string HandleLine(const std::string& line) {
    Json req;
    std::string l = line;
    while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
    if (l.empty()) return "";
    if (l[0] == '{') {
        if (!Json::parse(l, req)) return Err("bad JSON").dump();
    } else {
        req = FromText(l, "anon");
    }
    // Clock 2026-11-06: every command goes into the ring a crash report ends with
    std::string cl = req.str("cmd");                                                                  // Clock 2026-11-06
    if (const Json* a = req.get("args")) for (auto& v : a->a) cl += " " + (v.type == Json::Str ? v.s : v.dump());  // Clock
    if (req.flag("unsafe")) cl += " --unsafe";                                                        // Clock 2026-11-06
    unsigned long long seq = ClockNoteCommand(req.str("agent", "anon"), cl);                          // Clock 2026-11-06
    Json r;
    try {  // /EHa: an access violation in a command answers instead of taking the game down
        r = Handle(req);
    } catch (...) {
        r = Err("the door raised an exception handling this command");
        NoteErrorInternal("door", req.str("cmd").c_str());
    }
    ClockNoteResult(seq, r.flag("ok") ? "ok" : "error: " + r.str("error"));  // Clock 2026-11-06
    return r.dump();
}

// ---------------------------------------------------------------- pipe
DWORD WINAPI ClientThread(void* h) {
    HANDLE pipe = (HANDLE)h;
    std::string buf;
    char chunk[4096];
    for (;;) {
        DWORD n = 0;
        if (!ReadFile(pipe, chunk, sizeof(chunk), &n, nullptr) || n == 0) break;
        buf.append(chunk, n);
        size_t nl;
        while ((nl = buf.find('\n')) != std::string::npos) {
            std::string line = buf.substr(0, nl);
            buf.erase(0, nl + 1);
            std::string out = HandleLine(line);
            if (out.empty()) continue;
            out += "\n";
            DWORD w;
            if (!WriteFile(pipe, out.data(), (DWORD)out.size(), &w, nullptr)) { buf.clear(); goto done; }
            FlushFileBuffers(pipe);
        }
        if (buf.size() > (1 << 20)) break;  // no newline in 1 MB: not a door client
    }
done:
    DisconnectNamedPipe(pipe);
    CloseHandle(pipe);
    return 0;
}

DWORD WINAPI ServerThread(void*) {
    // owner (this user) and SYSTEM only; remote clients rejected: nothing on the network
    PSECURITY_DESCRIPTOR sd = nullptr;
    ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;GA;;;OW)(A;;GA;;;SY)", SDDL_REVISION_1, &sd, nullptr);
    SECURITY_ATTRIBUTES sa{sizeof(sa), sd, FALSE};
    for (;;) {
        HANDLE pipe = CreateNamedPipeW(g_pipeName.c_str(), PIPE_ACCESS_DUPLEX,
                                       PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                       PIPE_UNLIMITED_INSTANCES, 1 << 16, 1 << 16, 0, sd ? &sa : nullptr);
        if (pipe == INVALID_HANDLE_VALUE) {
            Log("door: ERROR creating the pipe (%lu); retrying in 5 s", GetLastError());
            Sleep(5000);
            continue;
        }
        BOOL ok = ConnectNamedPipe(pipe, nullptr) ? TRUE : (GetLastError() == ERROR_PIPE_CONNECTED);
        if (!ok) { CloseHandle(pipe); continue; }
        HANDLE t = CreateThread(nullptr, 0, ClientThread, pipe, 0, nullptr);
        if (t) CloseHandle(t); else { DisconnectNamedPipe(pipe); CloseHandle(pipe); }
    }
}

}  // namespace

// ================================================================ helpers
std::string Lower(std::string s) {
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

std::vector<std::string> Split(const std::string& line) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && isspace((unsigned char)line[i])) i++;
        if (i >= line.size()) break;
        std::string w;
        if (line[i] == '"') {
            i++;
            while (i < line.size() && line[i] != '"') w += line[i++];
            i++;
        } else {
            while (i < line.size() && !isspace((unsigned char)line[i])) w += line[i++];
        }
        out.push_back(w);
    }
    return out;
}

}  // namespace door

// ================================================================ public API
void ClockInstall();  // Clock 2026-11-06: src\door\clock.cpp
bool DoorEnabled() { return door::g_on; }
const char* DoorInstance() { return door::g_instance.c_str(); }

void DoorInstall() {
#ifdef LPC_NO_DOOR
    Log("door: not in this build");
    return;
#else
    if (!GetPrivateProfileIntW(L"Dev", L"Door", 0, (g_gameDir + L"\\LPC.ini").c_str())) { Log("door: off ([Dev] Door=0)"); return; }
    size_t s = g_gameDir.find_last_of(L"\\/");
    std::wstring inst = s == std::wstring::npos ? g_gameDir : g_gameDir.substr(s + 1);
    door::g_instance = door::Narrow(inst);
    door::g_pipeName = L"\\\\.\\pipe\\lpc-door-" + inst;
    door::GateInit();
    ClockInstall();  // Clock 2026-11-06: door time control hooks + command ring (src\door\clock.cpp)
    door::g_on = true;
    CloseHandle(CreateThread(nullptr, 0, door::ServerThread, nullptr, 0, nullptr));
    Log("door: open on \\\\.\\pipe\\lpc-door-%s (local only; work\\door\\door.py)", door::g_instance.c_str());
#endif
}

void ClockSafePoint();  // Turbo 2026-11-29: src\door\clock.cpp
void DoorSafePoint() {
    if (!door::g_on) return;
    ClockSafePoint();  // Turbo 2026-11-29: `time draw <k>` (src\door\clock.cpp); first, away from the others' lines
    double t0 = FtNowMs();  // Smooth 2026-11-06: safe-point time per frame (dev\frametimes.cpp)
    door::RewindSafePoint();  // Rewind: held anim layers + the 30 s history ring (off unless rewind on / [Dev] RewindRing=1); before the jobs so they see this frame
    door::GateSafePoint();
    static int probe = GetPrivateProfileIntW(L"Smooth", L"Probe", 1, (g_gameDir + L"\\LPC.ini").c_str());  // Smooth 2026-11-06 bisect switch: [Smooth] Probe=0 = no unit scan / event polls
    if (probe) door::ProbeSafePoint();  // Probe 2026-11-06: unit scan + event polls (src/door/probe.cpp)
    { void TracerSafePoint(); TracerSafePoint(); }  // Tracer 2026-11-29: voices -> their starters (src/dev/tracer.cpp)
    FrameTimesAdd(FT_SAFE, FtNowMs() - t0);  // Smooth 2026-11-06
}
void DoorNotePresent() { if (door::g_on) door::NotePresentInternal(); }
void DoorNoteError(const char* source, const char* what) { if (door::g_on) door::NoteErrorInternal(source, what); }
void DoorNoteLog(const char* line) {
    if (!door::g_on || !line) return;
    if (strstr(line, "door: ")) return;  // our own lines
    if (strstr(line, "ERROR") || strstr(line, "MISMATCH") || strstr(line, "crash report"))
    {  // Probe 2026-11-06: the line also goes into the event ring
        door::NoteErrorInternal("log", line);
        door::ProbeNoteLog(line);  // Probe 2026-11-06
    }
}
std::string DoorCrashSummary() { return door::g_on ? door::CrashSummaryInternal() : std::string(); }

// Report 2026-11-29: the bug report's state reads (src\dev\bugreport.cpp, its worker thread). Only read-only commands, the
// same answers an agent gets through the pipe; works with the door off too (no pipe, no events then).
door::Json DoorReadForReport(const std::string& line) {
    door::Json req = door::FromText(line, "report");
    std::string cmd = door::Lower(req.str("cmd"));
    std::string a0;
    if (const door::Json* a = req.get("args")) if (!a->a.empty()) a0 = door::Lower(a->a[0].s);
    bool ok = cmd == "status" || cmd == "read" ||
              (cmd == "mission" && (a0 == "status" || a0 == "flags" || a0 == "demo" || a0 == "vs")) ||
              (cmd == "party" && a0 == "status") || (cmd == "time" && a0 == "read") || (cmd == "frametimes" && a0 == "read");
    if (!ok) return door::Err("not a read: " + line);
    try { return door::Handle(req); } catch (...) { return door::Err("exception reading " + line); }
}

bool DoorSubmitText(const std::string& line, const std::string& agent, std::string* why) {
    if (!door::g_on) { if (why) *why = "door off"; return false; }
    door::Json req = door::FromText(line, agent);
    std::string cmd = door::Lower(req.str("cmd"));
    if (cmd != "warp") { if (why) *why = "only warp commands can be queued without waiting"; return false; }
    // run it like a pipe request, but on a worker thread so the caller (game thread) never waits for itself
    struct Ctx { door::Json req; };
    auto* c = new Ctx{req};
    HANDLE t = CreateThread(nullptr, 0, [](void* p) -> DWORD {
        auto* c = (Ctx*)p;
        door::Json r = door::Handle(c->req);
        Log("door: LPC.warp '%s': %s", c->req.dump().c_str(), r.dump().c_str());
        delete c;
        return 0;
    }, c, 0, nullptr);
    if (!t) { delete c; if (why) *why = "no thread"; return false; }
    CloseHandle(t);
    return true;
}
