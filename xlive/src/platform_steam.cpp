// SteamPlatform: Steamworks flat API (steam_api_flat.h) running as Spacewar (480). Built only with
// /DLPC_HAVE_STEAM (build.bat sets it when tools\xlive_paths.py finds the Steamworks SDK).
//   datagrams: ISteamNetworkingMessages, channel 0, unreliable (NAT punch + Valve relay included)
//   lobbies:   ISteamMatchmaking, public lobbies filtered on our private tag + version key
//   invites:   ActivateGameOverlayInviteDialog; GameLobbyJoinRequested_t and "+connect_lobby <id>" -> JoinRequested
//   presence:  SetRichPresence("connect", "+connect_lobby <id>") so friends can join from the friends list
// Callbacks use manual dispatch on the game thread (Frame, from XLiveRender). Receiving runs on our rx thread
// (ISteamNetworkingMessages is thread-safe).
//
// WRITTEN BEFORE THE SDK WAS AVAILABLE: names follow the SDK 1.5x/1.6x flat header; expect a few compile fixes
// when the SDK arrives (marked VERIFY).
#include "common.h"
#include "platform.h"

#ifndef LPC_HAVE_STEAM
IPlatform* CreateSteamPlatform() { return nullptr; }
#else
#include <steam/steam_api_flat.h>
#include <deque>
#include <set>
#include <mutex>
#include <cstdio>

class SteamPlatform : public IPlatform {
    ISteamUser* user_ = nullptr;
    ISteamFriends* friends_ = nullptr;
    ISteamMatchmaking* mm_ = nullptr;
    ISteamNetworkingMessages* nm_ = nullptr;
    ISteamNetworkingUtils* nu_ = nullptr;
    HSteamPipe pipe_ = 0;
    uint64_t self_ = 0;
    std::set<uint64_t> lobbies_;  // lobbies we are in
    std::mutex mx_;
    std::deque<PlatformEvent> ev_;
    SteamAPICall_t createCall_ = 0, listCall_ = 0;

    void Push(PlatformEvent e) { std::lock_guard<std::mutex> l(mx_); ev_.push_back(std::move(e)); }
    static SteamNetworkingIdentity Ident(uint64_t id) {
        SteamNetworkingIdentity i;
        SteamAPI_SteamNetworkingIdentity_Clear(&i);
        SteamAPI_SteamNetworkingIdentity_SetSteamID64(&i, id);
        return i;
    }

public:
    const char* Name() override { return "Steam"; }
    bool Init() override {
        // Spacewar (LPCNet.ini SteamAppId, default 480), separate from the LP2 Steam install. No steam_appid.txt.
        char app[16];
        _snprintf_s(app, _TRUNCATE, "%u", g_cfg.steamAppId);
        SetEnvironmentVariableA("SteamAppId", app);
        SetEnvironmentVariableA("SteamGameId", app);
        // XliveSetup: SteamSimulate=nosteam (test copies) fails here without loading steam_api or contacting Steam
        if (!_stricmp(g_cfg.steamSimulate.c_str(), "nosteam")) {
            Logf("steam: SteamSimulate=nosteam: start fails as if Steam were not running");
            NetStatus("fail", "steam_not_running", "simulated");
            return false;
        }
        // steam_api.dll is delay-loaded (Dummy/Local never need it); without it, the first call would throw.
        // Only the game folder's copy (no search path: never some other program's steam_api.dll).
        if (!LoadLibraryW((g_gameDir + L"\\steam_api.dll").c_str())) {
            Logf("steam: steam_api.dll not found next to the game (run work\\xlive\\install.bat from an SDK build)");
            NetStatus("fail", "no_steam_api", "steam_api.dll is not in the game folder");
            return false;
        }
        SteamErrMsg err = {};
        ESteamAPIInitResult ir = SteamAPI_InitFlat(&err);
        if (ir != k_ESteamAPIInitResult_OK) {
            Logf("steam: SteamAPI_InitFlat failed (%d): %s. Is Steam running and signed in?", (int)ir, err);
            NetStatus("fail", ir == k_ESteamAPIInitResult_NoSteamClient ? "steam_not_running"
                              : ir == k_ESteamAPIInitResult_VersionMismatch ? "steam_version" : "steam_init", err);
            return false;
        }
        SteamAPI_ManualDispatch_Init();
        pipe_ = SteamAPI_GetHSteamPipe();
        user_ = SteamAPI_SteamUser();
        friends_ = SteamAPI_SteamFriends();
        mm_ = SteamAPI_SteamMatchmaking();
        nm_ = SteamAPI_SteamNetworkingMessages_SteamAPI();
        nu_ = SteamAPI_SteamNetworkingUtils_SteamAPI();
        if (!user_ || !friends_ || !mm_ || !nm_ || !nu_) {
            Logf("steam: an interface is missing");
            NetStatus("fail", "steam_version", "an interface is missing");
            return false;
        }
        self_ = SteamAPI_ISteamUser_GetSteamID(user_);
        SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess(nu_);
        Logf("steam: signed in as %016llx '%s' (app %u), lobby tag '%s' version '%s'", self_, SelfName().c_str(),
             g_cfg.steamAppId, g_cfg.lobbyTag.c_str(), g_cfg.versionKey.c_str());
        // started from a friend's "Join game": +connect_lobby <id>
        const char* cl = GetCommandLineA();
        const char* c = cl ? strstr(cl, "+connect_lobby") : nullptr;
        if (c) {
            PlatformEvent e;
            e.type = PEvt::JoinRequested;
            e.lobby = _strtoui64(c + 14, nullptr, 10);
            if (e.lobby) Push(e);
        }
        return true;
    }
    void Shutdown() override {
        for (uint64_t l : lobbies_) SteamAPI_ISteamMatchmaking_LeaveLobby(mm_, l);
        SteamAPI_Shutdown();
    }

    void Frame() override {
        SteamAPI_ManualDispatch_RunFrame(pipe_);
        CallbackMsg_t cb;
        while (SteamAPI_ManualDispatch_GetNextCallback(pipe_, &cb)) {
            OnCallback(cb);
            SteamAPI_ManualDispatch_FreeLastCallback(pipe_);
        }
    }

    void OnCallback(const CallbackMsg_t& cb) {
        switch (cb.m_iCallback) {
        case SteamAPICallCompleted_t::k_iCallback: {
            auto* done = (SteamAPICallCompleted_t*)cb.m_pubParam;
            char buf[512];
            bool failed = false;
            if (!SteamAPI_ManualDispatch_GetAPICallResult(pipe_, done->m_hAsyncCall, buf, sizeof(buf), done->m_iCallback,
                                                          &failed))
                break;
            if (done->m_iCallback == LobbyCreated_t::k_iCallback) {
                auto* r = (LobbyCreated_t*)buf;
                PlatformEvent e;
                e.type = PEvt::LobbyCreated;
                e.ok = !failed && r->m_eResult == k_EResultOK;
                e.lobby = r->m_ulSteamIDLobby;
                if (e.ok) {
                    lobbies_.insert(e.lobby);
                    SteamAPI_ISteamMatchmaking_SetLobbyData(mm_, e.lobby, "tag", g_cfg.lobbyTag.c_str());
                    SteamAPI_ISteamMatchmaking_SetLobbyData(mm_, e.lobby, "ver", g_cfg.versionKey.c_str());
                }
                Push(e);
            } else if (done->m_iCallback == LobbyMatchList_t::k_iCallback) {
                auto* r = (LobbyMatchList_t*)buf;
                PlatformEvent e;
                e.type = PEvt::LobbyList;
                // XliveSetup: the version key is checked here, not in the Steam filter, so a game of another
                // version is seen and named ("your friend has another version") instead of silently missing
                int other = 0;
                std::string otherVer;
                for (uint32 i = 0; !failed && i < r->m_nLobbiesMatching; i++) {
                    uint64_t l = SteamAPI_ISteamMatchmaking_GetLobbyByIndex(mm_, (int)i);
                    const char* v = SteamAPI_ISteamMatchmaking_GetLobbyData(mm_, l, "ver");
                    if (v && g_cfg.versionKey == v) { e.lobbies.push_back(l); continue; }
                    other++;
                    otherVer = v ? v : "";
                }
                if (failed) NetNote("search_failed", "Steam lobby search failed");
                else if (e.lobbies.empty() && other) {
                    char d[160];
                    _snprintf_s(d, _TRUNCATE, "%d|%s|%s", other, otherVer.c_str(), g_cfg.versionKey.c_str());
                    NetNote("other_version", d);
                }
                Push(e);
            }
            break;
        }
        case LobbyEnter_t::k_iCallback: {
            auto* r = (LobbyEnter_t*)cb.m_pubParam;
            PlatformEvent e;
            e.type = PEvt::LobbyEntered;
            e.lobby = r->m_ulSteamIDLobby;
            e.ok = r->m_EChatRoomEnterResponse == k_EChatRoomEnterResponseSuccess;
            if (e.ok) lobbies_.insert(e.lobby);
            if (SteamAPI_ISteamMatchmaking_GetLobbyOwner(mm_, e.lobby) != self_ || !e.ok) Push(e);  // creator gets LobbyCreated
            break;
        }
        case LobbyChatUpdate_t::k_iCallback: {
            auto* r = (LobbyChatUpdate_t*)cb.m_pubParam;
            PlatformEvent e;
            e.type = (r->m_rgfChatMemberStateChange & k_EChatMemberStateChangeEntered) ? PEvt::MemberJoined : PEvt::MemberLeft;
            e.lobby = r->m_ulSteamIDLobby;
            e.user = r->m_ulSteamIDUserChanged;
            Push(e);
            break;
        }
        case LobbyDataUpdate_t::k_iCallback: {
            auto* r = (LobbyDataUpdate_t*)cb.m_pubParam;
            if (r->m_ulSteamIDMember != r->m_ulSteamIDLobby) break;  // member data: not used
            PlatformEvent e;
            e.type = PEvt::LobbyData;
            e.lobby = r->m_ulSteamIDLobby;
            e.ok = r->m_bSuccess != 0;
            Push(e);
            break;
        }
        case GameLobbyJoinRequested_t::k_iCallback: {
            auto* r = (GameLobbyJoinRequested_t*)cb.m_pubParam;
            PlatformEvent e;
            e.type = PEvt::JoinRequested;
            e.lobby = r->m_steamIDLobby.ConvertToUint64();
            e.user = r->m_steamIDFriend.ConvertToUint64();
            Push(e);
            break;
        }
        case GameRichPresenceJoinRequested_t::k_iCallback: {  // "Join game" from the friends list (game running)
            auto* r = (GameRichPresenceJoinRequested_t*)cb.m_pubParam;
            const char* c = strstr(r->m_rgchConnect, "+connect_lobby");
            PlatformEvent e;
            e.type = PEvt::JoinRequested;
            e.lobby = c ? _strtoui64(c + 14, nullptr, 10) : 0;
            e.user = r->m_steamIDFriend.ConvertToUint64();
            if (e.lobby) Push(e);
            break;
        }
        case SteamNetworkingMessagesSessionRequest_t::k_iCallback: {
            auto* r = (SteamNetworkingMessagesSessionRequest_t*)cb.m_pubParam;
            SteamAPI_ISteamNetworkingMessages_AcceptSessionWithUser(nm_, r->m_identityRemote);  // private game: accept
            break;
        }
        case SteamNetworkingMessagesSessionFailed_t::k_iCallback:
            Logf("steam: networking session failed");  // VERIFY: log m_info.m_eEndReason
            break;
        }
    }

    uint64_t SelfId() override { return self_; }
    std::string SelfName() override { return SteamAPI_ISteamFriends_GetPersonaName(friends_); }
    std::string PeerName(uint64_t id) override { return SteamAPI_ISteamFriends_GetFriendPersonaName(friends_, id); }

    bool Send(uint64_t peer, const void* data, int len) override {
        SteamNetworkingIdentity id = Ident(peer);
        EResult r = SteamAPI_ISteamNetworkingMessages_SendMessageToUser(
            nm_, id, data, (uint32)len, k_nSteamNetworkingSend_UnreliableNoNagle | k_nSteamNetworkingSend_AutoRestartBrokenSession, 0);
        return r == k_EResultOK;
    }
    int Recv(uint64_t* from, void* buf, int cap, int timeoutMs) override {
        DWORD start = GetTickCount();
        for (;;) {
            SteamNetworkingMessage_t* m = nullptr;
            if (SteamAPI_ISteamNetworkingMessages_ReceiveMessagesOnChannel(nm_, 0, &m, 1) == 1 && m) {
                int n = m->m_cbSize < cap ? m->m_cbSize : cap;
                memcpy(buf, m->m_pData, n);
                *from = SteamAPI_SteamNetworkingIdentity_GetSteamID64(&m->m_identityPeer);
                SteamAPI_SteamNetworkingMessage_t_Release(m);
                return n;
            }
            if ((int)(GetTickCount() - start) >= timeoutMs) return -1;
            Sleep(1);
        }
    }
    int BroadcastPeers(uint64_t* out, int cap) override {
        std::set<uint64_t> peers;
        for (uint64_t l : lobbies_) {
            int n = SteamAPI_ISteamMatchmaking_GetNumLobbyMembers(mm_, l);
            for (int i = 0; i < n; i++) {
                uint64_t m = SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex(mm_, l, i);
                if (m != self_) peers.insert(m);
            }
        }
        int k = 0;
        for (uint64_t p : peers)
            if (k < cap) out[k++] = p;
        return k;
    }
    int PingMs(uint64_t peer) override {
        SteamNetworkingIdentity id = Ident(peer);
        SteamNetConnectionRealTimeStatus_t st;
        if (SteamAPI_ISteamNetworkingMessages_GetSessionConnectionInfo(nm_, id, nullptr, &st) ==
            k_ESteamNetworkingConnectionState_Connected && st.m_nPing > 0)
            return st.m_nPing;
        return 60;  // not measured yet
    }
    bool PeerAlive(uint64_t peer) override {
        for (uint64_t l : lobbies_) {
            int n = SteamAPI_ISteamMatchmaking_GetNumLobbyMembers(mm_, l);
            for (int i = 0; i < n; i++)
                if (SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex(mm_, l, i) == peer) return true;
        }
        return lobbies_.empty();  // outside a lobby (System Link on LAN): no membership to check
    }

    void LobbyCreate(int maxMembers) override {
        createCall_ = SteamAPI_ISteamMatchmaking_CreateLobby(mm_, k_ELobbyTypePublic, maxMembers);
    }
    void LobbyJoin(uint64_t lobby) override { SteamAPI_ISteamMatchmaking_JoinLobby(mm_, lobby); }
    void LobbyLeave(uint64_t lobby) override {
        SteamAPI_ISteamMatchmaking_LeaveLobby(mm_, lobby);
        lobbies_.erase(lobby);
    }
    void LobbyRequestList() override {
        SteamAPI_ISteamMatchmaking_AddRequestLobbyListStringFilter(mm_, "tag", g_cfg.lobbyTag.c_str(), k_ELobbyComparisonEqual);
        SteamAPI_ISteamMatchmaking_AddRequestLobbyListDistanceFilter(mm_, k_ELobbyDistanceFilterWorldwide);
        listCall_ = SteamAPI_ISteamMatchmaking_RequestLobbyList(mm_);
    }
    void LobbyRequestData(uint64_t lobby) override { SteamAPI_ISteamMatchmaking_RequestLobbyData(mm_, lobby); }
    bool LobbySetData(uint64_t lobby, const char* key, const std::string& value) override {
        return SteamAPI_ISteamMatchmaking_SetLobbyData(mm_, lobby, key, value.c_str());
    }
    std::string LobbyGetData(uint64_t lobby, const char* key) override {
        const char* v = SteamAPI_ISteamMatchmaking_GetLobbyData(mm_, lobby, key);
        return v ? v : "";
    }
    void LobbySetMemberData(uint64_t lobby, const char* key, const std::string& value) override {
        SteamAPI_ISteamMatchmaking_SetLobbyMemberData(mm_, lobby, key, value.c_str());
    }
    std::string LobbyGetMemberData(uint64_t lobby, uint64_t user, const char* key) override {
        const char* v = SteamAPI_ISteamMatchmaking_GetLobbyMemberData(mm_, lobby, user, key);
        return v ? v : "";
    }
    int LobbyMembers(uint64_t lobby, uint64_t* out, int cap) override {
        int n = SteamAPI_ISteamMatchmaking_GetNumLobbyMembers(mm_, lobby);
        if (!out) return n;
        int k = 0;
        for (int i = 0; i < n && k < cap; i++) out[k++] = SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex(mm_, lobby, i);
        return k;
    }
    int LobbyMaxMembers(uint64_t lobby) override { return SteamAPI_ISteamMatchmaking_GetLobbyMemberLimit(mm_, lobby); }
    uint64_t LobbyOwner(uint64_t lobby) override { return SteamAPI_ISteamMatchmaking_GetLobbyOwner(mm_, lobby); }
    bool LobbySetOwner(uint64_t lobby, uint64_t u) override { return SteamAPI_ISteamMatchmaking_SetLobbyOwner(mm_, lobby, u); }
    void LobbySetJoinable(uint64_t lobby, bool j) override { SteamAPI_ISteamMatchmaking_SetLobbyJoinable(mm_, lobby, j); }

    bool IsFriend(uint64_t id) override {
        return SteamAPI_ISteamFriends_GetFriendRelationship(friends_, id) == k_EFriendRelationshipFriend;
    }
    void ShowInviteOverlay(uint64_t lobby) override { SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog(friends_, lobby); }
    void ShowOverlay(const char* dialog, uint64_t user) override {
        if (user) SteamAPI_ISteamFriends_ActivateGameOverlayToUser(friends_, dialog, user);
        else SteamAPI_ISteamFriends_ActivateGameOverlay(friends_, dialog);
    }
    void SetRichPresence(const char* key, const char* value) override {
        SteamAPI_ISteamFriends_SetRichPresence(friends_, key, value);
    }
    bool PollEvent(PlatformEvent* e) override {
        std::lock_guard<std::mutex> l(mx_);
        if (ev_.empty()) return false;
        *e = std::move(ev_.front());
        ev_.pop_front();
        return true;
    }
};

IPlatform* CreateSteamPlatform() { return new SteamPlatform(); }
#endif
