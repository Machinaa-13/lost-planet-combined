// Door commands for the LP1 mission runtime (Forge, 2026-11-02): "mission ..." (notes\door.md, notes\lp1-missions.md).
// Reads answer at once; changes are gatekeeper jobs in area "lp1:mission" (claimable, logged, flag changes undoable).
//   mission [status] | flags | zones          read
//   mission fire <h3|s5>                      run a zone's actions now (h = trigger zone, s = spawn zone)
//   mission flag <kind> <no> <0|1|2>          clear / set / toggle one flag (KIND 8..15 = mission [0..7], 16 = [8] radio)
//   mission flag <kind> 0x<word>              set a whole flag word
//   mission clear                             mission [7] bit 0x1 (the clear flag)
//   mission reload                            re-read lpc\<stage>\mission.json (flags and zone state kept)
//   mission on | off                          the [LP1Test] Mission switch, live (the AreaSet table from the next warp)
//   mission die                               your character's life to 0 (death / respawn tests; god mode off)
//   mission restart                           back to the last checkpoint (flag snapshot + warp + teleport)
//   mission fresh                             forget checkpoint + mission: the next LP1 load is a mission start
//   mission next | close                      the clear panel: on to the next mission / stay
//   mission say <kind> <no>                   show a radio message (test)
//   mission gauge on|off                      Battle Gauge host rule ([Rules] BattleGauge), live
//   mission kill <group|boss> [hard]          test kills: life 0 through the game setter (hard: vtable slot 12)
#include "../door/door_internal.h"
#include "mission.h"
#include "lp1_squad.h"   // Squad1 2026-11-02: mission squad ...
#include "lp1_doors.h"   // Hatch 2026-11-02: mission doors / door <n> open|close|auto|fire
#include "lp1_events.h"  // Script 2026-11-02: mission events / event / npc / tut
#include "lp1_voice.h"   // Chime 2026-11-02: mission audio [voice <kind> <no>|cue <name>|stop]
#include "lp1_demo.h"    // Cine 2026-11-03: mission demo [status] | demo play <name> | demo skip
#include "lp1_ak10.h"    // Ak10 2026-11-03: mission ak10 [log]
#include "lp1_grapple.h" // Squad2 2026-11-08: mission grapple
#include "lp1_break.h"   // Props2 2026-11-08: mission break
#include "lp1_crumble.h" // Crumble 2026-11-24: mission crumble
#include "lp1_odds.h"    // Odds 2026-11-08: mission odds
#include "lp1_doorsfx.h" // Gait 2026-11-08: mission doorsfx
#include "lp1_npcaim.h"  // Gait 2026-11-08: mission npcaim
#include "lp1_ledge.h"   // Ledge 2026-11-24: mission ledge
#include "lp1_move.h"    // Ledge 2026-11-24: mission move
#include "lp1_routenodes.h"   // Squad7 2026-12-23: mission routes

door::Json Lp1BodiesJson();   // Pirate1 2026-12-23: mission bodies (lp1_chars.cpp)

namespace door {

Json DemoCommand(const std::vector<std::string>& args, const std::string& agent);   // Cine 2026-11-03 (lp1_demo.cpp)
Json GunsCommand(const std::vector<std::string>& args);  // Guns1 2026-12-23 (lp1_guns.cpp)
Json ToughCommand(const std::vector<std::string>& args, const std::string& agent);  // Akfix 2026-11-24 (lp1_tough.cpp)
Json GreenEyeCommand(const std::vector<std::string>& args, const std::string& agent);  // GreenEye 2026-11-28 (lp1_greeneye.cpp)
Json ObjDmgCommand(const std::vector<std::string>& args, const std::string& agent);  // Crumble6 2026-11-29 (lp1_objdmg.cpp)
Json LostCommand(const std::vector<std::string>& args, const std::string& agent);  // Crumble6 2026-11-30 (lp1_lost.cpp)
Json HitSideCommand(const std::vector<std::string>& args, const std::string& agent);  // Roof105 2026-12-06 (lp1_hitside.cpp)
Json KnockCommand(const std::vector<std::string>& args, const std::string& agent);  // Hybrid1 2026-12-08 (lp1_knock.cpp)

Json MissionCommand(const std::vector<std::string>& args, const std::string& agent) {
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    std::string sub = Lower(arg(0));
    if (sub.empty() || sub == "status" || sub == "flags" || sub == "zones") return Lp1MissionJson(sub.empty() ? "status" : sub);
    if (sub == "doors") return Lp1DoorsJson();   // Hatch 2026-11-02
    if (sub == "ak10") return Ak10Command(args, agent);   // Ak10 2026-11-03: LP1 uAk10 status (lp1_ak10.cpp)
    if (sub == "guns") return GunsCommand(args);   // Guns1 2026-12-23: LP1 machine gun / shotgun / VS gatling (lp1_guns.cpp)
    if (sub == "tough") return ToughCommand(args, agent);   // Akfix 2026-11-24: LP1 toughness / co-op health (lp1_tough.cpp)
    if (sub == "greeneye") return GreenEyeCommand(args, agent);   // GreenEye 2026-11-28: Green Eye break effects / SE / glow / shapes (lp1_greeneye.cpp)
    if (sub == "grapple") return Lp1GrappleJson();        // Squad2 2026-11-08: AI grapple spots / events (lp1_grapple.cpp)
    if (sub == "crumble") return CrumbleCommand(args, agent); // Crumble 2026-11-24: LP1 break sequences (lp1_crumble.cpp)
    if (sub == "break") return BreakCommand(args, agent); // Props2 2026-11-08: LP1 breakables (lp1_break.cpp)
    if (sub == "objdmg") return ObjDmgCommand(args, agent); // Crumble6 2026-11-29: object hit log (lp1_objdmg.cpp)
    if (sub == "lost") return LostCommand(args, agent);     // Crumble6 2026-11-30: LP1 lost-target rule (lp1_lost.cpp)
    if (sub == "knock") return KnockCommand(args, agent);   // Hybrid1 2026-12-08: knock-down rule + counts (lp1_knock.cpp)
    if (sub == "hitside") return HitSideCommand(args, agent);   // Roof105 2026-12-06: LP1 same-side contacts (lp1_hitside.cpp)
    if (sub == "bodies") return Lp1BodiesJson();   // Pirate1 2026-12-23: enemy humans with / without a body (lp1_chars.cpp)
    if (sub == "routes") {   // Squad7 2026-12-23: LP1 marked route nodes (lp1_routenodes.cpp)
        unsigned c[5] = {};
        Lp1RouteCounters(&c[0], &c[1], &c[2], &c[3], &c[4]);
        Json j = Json::Object();
        j["ok"] = true; j["on"] = Lp1RouteOn(); j["conds"] = (double)c[0]; j["conds_yes"] = (double)c[1];
        j["points"] = (double)c[2]; j["points_missed"] = (double)c[3]; j["to_player"] = (double)c[4]; j["run_vetoes"] = (double)Lp1RouteVetoes();
        return j;
    }
    if (sub == "odds") return Lp1OddsCommand(args);              // Odds 2026-11-08: rotors, damage gates, deaths (lp1_odds.cpp)
    if (sub == "ledge") {   // Ledge 2026-11-24: ledge rappel rim status (lp1_ledge.cpp)
        Json r = Json::Object();
        r["ok"] = true;
        r["status"] = Lp1LedgeStatus() + " | " + Lp1MoveStatus();
        return r;
    }
    if (sub == "vs") {   // VsMove 2026-11-26: your VS on LP1 stages: walk / turn speed / take-off carry (lp1_vsmove.cpp)
        std::string Lp1VsMoveStatus();
        Json r = Json::Object();
        r["ok"] = true;
        r["status"] = Lp1VsMoveStatus();
        return r;
    }
    if (sub == "doorsfx" || sub == "npcaim") {   // Gait 2026-11-08: door sounds / squad aim status (lp1_doorsfx.cpp, lp1_npcaim.cpp)
        Json r = Json::Object();
        r["ok"] = true;
        r["status"] = sub == "doorsfx" ? Lp1DoorSfxStatus() : Lp1NpcAimStatus();
        return r;
    }

    Job j;
    j.agent = agent;
    j.area = "lp1:mission";
    j.kind = "mission";
    for (size_t i = 0; i < args.size(); i++) { if (i) j.target += " "; j.target += args[i]; }

    if (sub == "fire") {
        std::string zone = Lower(arg(1));
        if (zone.empty()) { Json e = Json::Object(); e["ok"] = false; e["error"] = "mission fire <h3|s5> (door 'mission zones')"; return e; }
        j.apply = [zone](Applied& a, std::string* why) -> Step {
            std::string what;
            if (!Lp1MissionFireNow(zone, &what, why)) return Step::Failed;
            a.oldv = "-";
            a.newv = what;
            return Step::Done;
        };
    } else if (sub == "flag") {
        int kind = atoi(arg(1).c_str());
        std::string a2 = arg(2);
        if (args.size() < 3) { Json e = Json::Object(); e["ok"] = false; e["error"] = "mission flag <kind> <no> <0|1|2>  or  mission flag <kind> 0x<word>"; return e; }
        bool word = a2.rfind("0x", 0) == 0 || a2.rfind("0X", 0) == 0;
        unsigned value = (unsigned)strtoul(a2.c_str(), nullptr, 16);
        int no = atoi(a2.c_str()), ctrl = args.size() > 3 ? atoi(arg(3).c_str()) : 1;
        j.apply = [=](Applied& a, std::string* why) -> Step {
            unsigned oldw = 0, neww = 0;
            bool ok = word ? Lp1MissionWordNow(kind, value, &oldw, why) : Lp1MissionFlagNow(kind, no, ctrl, &oldw, &neww, why);
            if (!ok) return Step::Failed;
            if (word) neww = value;
            char b[64];
            _snprintf_s(b, _TRUNCATE, "kind %d 0x%08X", kind, oldw); a.oldv = b;
            _snprintf_s(b, _TRUNCATE, "kind %d 0x%08X", kind, neww); a.newv = b;
            a.undo = [kind, oldw](std::string* w) { unsigned x; return Lp1MissionWordNow(kind, oldw, &x, w); };
            return Step::Done;
        };
    } else if (sub == "clear") {
        j.apply = [](Applied& a, std::string* why) -> Step {
            unsigned o = 0, n = 0;
            if (!Lp1MissionFlagNow(15, 31, 1, &o, &n, why)) return Step::Failed;
            char b[32];
            _snprintf_s(b, _TRUNCATE, "0x%08X", o); a.oldv = b;
            _snprintf_s(b, _TRUNCATE, "0x%08X", n); a.newv = b;
            return Step::Done;
        };
    } else if (sub == "reload") {
        j.apply = [](Applied& a, std::string* why) -> Step {
            std::string what;
            if (!Lp1MissionReloadNow(&what, why)) return Step::Failed;
            a.oldv = "-"; a.newv = what;
            return Step::Done;
        };
    } else if (sub == "on" || sub == "off") {
        bool on = sub == "on";
        j.apply = [on](Applied& a, std::string*) -> Step {
            bool was = Lp1MissionOn();
            Lp1MissionSetOn(on);
            a.oldv = was ? "on" : "off"; a.newv = on ? "on" : "off";
            a.undo = [was](std::string*) { Lp1MissionSetOn(was); return true; };
            return Step::Done;
        };
    } else if (sub == "gauge") {   // mission gauge on|off: [Rules] BattleGauge live
        bool on = Lower(arg(1)) == "on" || arg(1) == "1";
        j.apply = [on](Applied& a, std::string*) -> Step {
            bool was = Lp1MissionGauge();
            Lp1MissionSetGauge(on);
            a.oldv = was ? "on" : "off"; a.newv = on ? "on" : "off";
            a.undo = [was](std::string*) { Lp1MissionSetGauge(was); return true; };
            return Step::Done;
        };
    } else if (sub == "fresh") {   // Flow4 2026-11-26: the next LP1 load is a mission start (test setup)
        j.area = "level";
        j.apply = [](Applied& a, std::string*) -> Step {
            Lp1MissionForget();
            a.oldv = "-"; a.newv = "checkpoint + mission forgotten: the next LP1 load is a mission start";
            a.watchSeconds = 0;
            return Step::Done;
        };
    } else if (sub == "badcp") {   // Mods1 2026-12-24 (test): the checkpoint is at a place you would fall from
        float x = (float)atof(arg(2).c_str()), y = (float)atof(arg(3).c_str()), z = (float)atof(arg(4).c_str());
        j.area = "level";
        j.apply = [x, y, z](Applied& a, std::string* why) -> Step {
            if (!Lp1MissionBadCheckpoint(x, y, z)) { *why = "no checkpoint yet"; return Step::Failed; }
            a.oldv = "-"; a.newv = "checkpoint moved";
            a.watchSeconds = 0;
            return Step::Done;
        };
    } else if (sub == "die") {
        j.area = "player";
        j.apply = [](Applied& a, std::string* why) -> Step {
            if (!Lp1MissionDieNow(why)) return Step::Failed;
            a.oldv = "alive"; a.newv = "life 0";
            a.watchSeconds = 0;
            return Step::Done;
        };
    } else if (sub == "restart" || sub == "next") {
        bool restart = sub == "restart";
        j.area = "level";
        j.apply = [restart](Applied& a, std::string* why) -> Step {
            if (!(restart ? Lp1MissionRestartNow(why) : Lp1MissionNextNow(why))) return Step::Failed;
            a.oldv = "-"; a.newv = restart ? "restart from checkpoint requested" : "next mission requested";
            a.watchSeconds = 0;
            return Step::Done;
        };
    } else if (sub == "kill") {   // mission kill <group|boss> [hard]: test kills (life 0 through the game's setter)
        int g = Lower(arg(1)) == "boss" ? -1 : atoi(arg(1).c_str());
        bool hard = Lower(arg(2)) == "hard";
        j.apply = [g, hard](Applied& a, std::string* why) -> Step {
            std::string what;
            if (!Lp1MissionKillGroupNow(g, hard, &what, why)) { if (why->empty()) *why = "no live unit in that group"; return Step::Failed; }
            a.oldv = "-"; a.newv = what;
            return Step::Done;
        };
    } else if (sub == "delete") {   // Crumble3 2026-11-28: mission delete <group>: the stage script's group delete (AreaSet CTRL 1), for tests
        int g = atoi(arg(1).c_str());
        j.apply = [g](Applied& a, std::string*) -> Step {
            Lp1MissionDelete(g, 1, "door mission delete");
            a.oldv = "-"; a.newv = "group " + std::to_string(g) + " deleted";
            return Step::Done;
        };
    } else if (sub == "close") {
        j.apply = [](Applied& a, std::string*) -> Step { Lp1MissionClosePanel(); a.oldv = "-"; a.newv = "panel closed"; return Step::Done; };
    } else if (sub == "say") {
        int kind = atoi(arg(1).c_str()), no = atoi(arg(2).c_str());
        j.apply = [kind, no](Applied& a, std::string* why) -> Step {
            if (!Lp1MissionSayNow(kind, no, why)) return Step::Failed;
            a.oldv = "-"; a.newv = "shown";
            return Step::Done;
        };
    } else if (sub == "demo") {   // Cine 2026-11-03: lp1_demo.cpp
        return DemoCommand(args, agent);
    } else if (sub == "events" || sub == "event" || sub == "npc" || sub == "tut") {   // Script 2026-11-02: lp1_events.cpp
        return EventsCommand(args, agent);
    } else if (sub == "board") {   // Hatch 2026-11-02: test: get into the nearest VS (LP2's AI ride request)
        j.area = "player";
        j.apply = [](Applied& a, std::string* why) -> Step {
            std::string res;
            if (!Lp1DoorBoardNow(&res, why)) return Step::Failed;
            a.oldv = "-"; a.newv = res;
            a.watchSeconds = 0;
            return Step::Done;
        };
    } else if (sub == "door") {   // Hatch 2026-11-02: mission door <n> open|close|auto|fire (lp1_doors.cpp)
        int n = atoi(arg(1).c_str());
        std::string what = Lower(arg(2));
        for (size_t i = 3; i < args.size(); i++) what += " " + args[i];
        j.area = "lp1:doors";
        j.apply = [n, what](Applied& a, std::string* why) -> Step {
            std::string res;
            if (!Lp1DoorCommandNow(n, what, &res, why)) return Step::Failed;
            a.oldv = "-"; a.newv = res;
            return Step::Done;
        };
    } else if (sub == "squad") {   // Squad1 2026-11-02: mission squad [move|face|mode|tp|despawn|wake <h3|#id|m2|all> ...] (lp1_squad.cpp)
        if (args.size() < 2) return Lp1SquadJson();
        if (Lower(args[1]) == "shots")   // Foes3 2026-12-04: the squad's rounds (mission squad shots [since N])
            return Lp1SquadShotsJson(args.size() > 3 ? (unsigned)strtoul(args[3].c_str(), nullptr, 10) : 0u);
        std::string line;
        for (size_t i = 1; i < args.size(); i++) { if (i > 1) line += " "; line += args[i]; }
        j.area = "lp1:squad";
        j.apply = [line](Applied& a, std::string* why) -> Step {
            std::string what;
            if (!Lp1SquadCommandNow(line, &what, why)) return Step::Failed;
            a.oldv = "-"; a.newv = what;
            return Step::Done;
        };
    } else if (sub == "audio") {   // Chime 2026-11-02: mission audio [voice <kind> <no> | cue <name...> | stop] (lp1_voice.cpp)
        std::string what = Lower(arg(1)), line;
        if (what.empty() || what == "status") return Lp1VoiceJson();
        for (size_t i = 2; i < args.size(); i++) { if (i > 2) line += " "; line += args[i]; }
        j.area = "lp1:audio";
        j.apply = [what, line](Applied& a, std::string* why) -> Step {
            bool ok = what == "stop" ? (Lp1VoiceStop(), true) : what == "voice" ? Lp1AudioCue(("voice " + line).c_str()) : Lp1AudioCue(line.c_str());
            if (!ok) { *why = "no such line / cue here (door 'mission audio' events)"; return Step::Failed; }
            a.oldv = "-"; a.newv = what + " " + line;
            a.watchSeconds = 0;
            return Step::Done;
        };
    } else {
        Json e = Json::Object();
        e["ok"] = false;
        e["error"] = "mission status|flags|zones|fire <h3|s5>|flag <kind> <no> <0|1|2>|flag <kind> 0x<word>|clear|reload|on|off|die|restart|fresh|next|close|say <kind> <no>|kill <group|boss> [hard]|delete <group>|gauge on|off";
        return e;
    }
    return Submit(j);
}

}  // namespace door
