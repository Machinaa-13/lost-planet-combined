// Co-op availability in one sentence (XliveSetup 2026-12-24; lead: "no silent failure any more").
// Our xlive.dll (0.2.0+) publishes, in this process's environment:
//   LPC_NET_XLIVE  = "<version>|<backend>"                      set in its DllMain; missing = an older xlive.dll
//   LPC_NET_STATUS = "<off|starting|ok|fail>|<reason>|<detail>"  Dummy = off; Steam/Local: ok or why it failed
//   LPC_NET_NOTE   = "<seq>|<kind>|<detail>"                     one event (other version, create / join failed)
// When the player opens the co-op search (aCampaignList) or a co-op lobby (aCampaignLobby, not Offline) and co-op
// can't work, a corner notice says why. Every new note is shown once. Solo play never sees any of it.
#include "lpc.h"
#include "ui/ui.h"
#include <string>
#include <vector>

unsigned UiLp2AlertSeq(int* id);   // ui_ingame.cpp

namespace {

std::string Env(const char* k) {
    char v[600];
    DWORD n = GetEnvironmentVariableA(k, v, sizeof(v));
    return n && n < sizeof(v) ? std::string(v, n) : std::string();
}

std::vector<std::string> Split(const std::string& s, char c, size_t max) {
    std::vector<std::string> out;
    size_t a = 0;
    while (out.size() + 1 < max) {
        size_t b = s.find(c, a);
        if (b == std::string::npos) break;
        out.push_back(s.substr(a, b - a));
        a = b + 1;
    }
    out.push_back(s.substr(a));
    while (out.size() < max) out.push_back("");
    return out;
}

int AlertId() {   // LP2's own alert box (sInfoManager 0x01852238: isReq +0x9F40, id +0x9F30); -2 = none
    __try {
        BYTE* info = *(BYTE**)0x01852238;
        if (!info || !info[0x9F40]) return -2;
        return *(int*)(info + 0x9F30);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -2; }
}
int OfflineFlag() {   // sGameManager +0x25F: 1 = Connection Type Offline
    __try {
        BYTE* gm = *(BYTE**)0x018520C0;
        return gm ? gm[0x25F] : -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

std::string g_scene, g_lastNote, g_logged;
double g_next;

}  // namespace

// Empty when co-op can work (or is still starting), else the sentence the player sees.
std::string NetCoopUnavailable() {
    std::string xl = Env("LPC_NET_XLIVE");
    if (xl.empty())
        return "Co-op isn't available: the game's xlive.dll is an older version without online play (the installer updates it).";
    auto st = Split(Env("LPC_NET_STATUS"), '|', 3);
    const std::string &state = st[0], &why = st[1], &detail = st[2];
    if (state == "off")
        return "Co-op is switched off on this PC (LPCNet.ini Backend=Dummy): friends can't join you and you can't join them, but solo play works as usual.";
    if (state != "fail") return "";
    if (why == "no_steam_api") return "Co-op isn't available: steam_api.dll is missing from the game folder.";
    if (why == "steam_not_running") return "Co-op isn't available: Steam isn't running or isn't signed in; start Steam, then restart the game.";
    if (why == "steam_version") return "Co-op isn't available: Steam and the game's steam_api.dll don't match; update Steam, then restart the game.";
    if (why == "no_steam_build") return "Co-op isn't available: this xlive.dll was built without Steam support.";
    return "Co-op isn't available: Steam refused online play (" + (detail.empty() ? why : detail) + ").";
}

static std::string NoteText(const std::string& kind, const std::string& detail) {
    if (kind == "other_version") {
        auto d = Split(detail, '|', 3);
        return "Found a co-op game of another version (theirs " + (d[1].empty() ? std::string("unknown") : d[1]) +
               ", yours " + d[2] + "): both players need the same build.";
    }
    if (kind == "create_failed") return "Couldn't create the co-op game on Steam: check that Steam is online.";
    if (kind == "join_failed") return "Couldn't join: the host's game is full, closed or gone.";
    if (kind == "qm_hosting") return "No game found. You're hosting now, and friends can join you here.";
    if (kind == "search_failed") return "The Steam game search failed: check that Steam is online.";
    return detail.empty() ? kind : detail;
}

// Game thread, every frame (dev\warp.cpp Tick); cheap: environment reads twice a second.
void NetStatusFrame() {
    double now = GetTickCount64() / 1000.0;
    if (now < g_next) return;
    g_next = now + 0.5;
    std::string line = Env("LPC_NET_XLIVE") + " " + Env("LPC_NET_STATUS");
    if (line != g_logged) {
        g_logged = line;
        Log("net: xlive %s", line == " " ? "(old: no status)" : line.c_str());
    }
    std::string note = Env("LPC_NET_NOTE");
    if (!note.empty() && note != g_lastNote) {
        g_lastNote = note;
        auto n = Split(note, '|', 3);
        std::string t = NoteText(n[1], n[2]);
        Log("net: note %s -> %s", note.c_str(), t.c_str());
        UiNotify(t.c_str(), UiNotifyKind::Error);
    }
    std::string scene = CurrentScene() ? CurrentScene() : "";
    // Create Game / Quick Match on System Link or Online that LP2 answers with its own alert box (seen: 0x28 with
    // Backend=Dummy, the lobby never opens): say why under it
    // Two ways to see it: our UI took the box over ([UI] NewAlerts: it may close LP2's at once), or LP2's own box is up.
    static int s_alert = -2;
    static unsigned s_seq = UiLp2AlertSeq(nullptr);
    int seqId = -2;
    unsigned seq = UiLp2AlertSeq(&seqId);
    int al = -2;
    if (seq != s_seq) { s_seq = seq; if (scene == "aCampaign") al = seqId; s_alert = scene == "aCampaign" ? AlertId() : -2; }
    else {
        int up = scene == "aCampaign" ? AlertId() : -2;
        if (up != s_alert) { s_alert = up; al = up; }
    }
    {
        // 0x28 (System Link: "connect more than one PC with an Ethernet cable": the link looks down with
        // Backend=Dummy; with the Connection Type check alone the notice never showed there) and 0x79 (the online
        // service failed) are network answers by themselves; any other alert counts only with a network Connection Type
        bool netAlert = al == 0x28 || al == 0x79;
        if (al >= 0 && !netAlert && OfflineFlag() != 0)
            Log("net: aCampaign: LP2 alert 0x%X with Connection Type offline flag %d: not a co-op answer", al, OfflineFlag());
        if (al >= 0 && (netAlert || OfflineFlag() == 0)) {
            std::string why = NetCoopUnavailable();
            if (!why.empty()) {
                Log("net: aCampaign (LP2 alert 0x%X): %s", al, why.c_str());
                UiNotify(why.c_str(), UiNotifyKind::Error);
            }
        }
    }
    if (scene == g_scene) return;
    g_scene = scene;
    bool coop = scene == "aCampaignList" || (scene == "aCampaignLobby" && OfflineFlag() == 0);
    if (!coop) return;
    std::string why = NetCoopUnavailable();
    if (why.empty()) return;
    Log("net: %s: %s", scene.c_str(), why.c_str());
    UiNotify(why.c_str(), UiNotifyKind::Error);
}
