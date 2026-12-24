// What the xlive emulation needs from the outside world. Two implementations:
//   LocalPlatform (platform_local.cpp): several LP2 instances on one PC. Shared memory for identities and lobbies,
//       UDP on 127.0.0.1 for datagrams. No Steam needed. This is the one-PC co-op test path.
//   SteamPlatform (platform_steam.cpp): Steamworks flat API as Spacewar (480). ISteamNetworkingMessages for
//       datagrams, ISteamMatchmaking lobbies, overlay invites, rich presence. Built only when the SDK is present.
// The emulation layer (emu_*.cpp) is the same for both, so everything above this interface is tested on one PC.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

enum class PEvt {
    LobbyCreated,    // ok, lobby
    LobbyEntered,    // ok, lobby (after LobbyJoin)
    LobbyList,       // lobbies (after LobbyRequestList)
    MemberJoined,    // lobby, user
    MemberLeft,      // lobby, user (also: disconnected)
    LobbyData,       // lobby (data arrived/changed)
    JoinRequested,   // lobby, user = friend who invited us (Steam: GameLobbyJoinRequested_t / +connect_lobby)
};

struct PlatformEvent {
    PEvt type;
    bool ok = true;
    uint64_t lobby = 0, user = 0;
    std::vector<uint64_t> lobbies;
};

class IPlatform {
public:
    virtual ~IPlatform() {}
    virtual const char* Name() = 0;
    virtual bool Init() = 0;      // false = unusable (the emulation then reports "no network")
    virtual void Shutdown() = 0;
    virtual void Frame() = 0;     // game thread, once per frame (from XLiveRender): callbacks, liveness

    // identity. Ids are 64-bit and stable per player (Steam: SteamID64).
    virtual uint64_t SelfId() = 0;
    virtual std::string SelfName() = 0;
    virtual std::string PeerName(uint64_t id) = 0;

    // unreliable datagrams, boundaries kept. Recv blocks up to timeoutMs; returns -1 when nothing arrived.
    virtual bool Send(uint64_t peer, const void* data, int len) = 0;
    virtual int Recv(uint64_t* from, void* buf, int cap, int timeoutMs) = 0;
    // who a LAN broadcast reaches: Local = every other running instance; Steam = the other members of our lobbies
    virtual int BroadcastPeers(uint64_t* out, int cap) = 0;
    virtual int PingMs(uint64_t peer) = 0;
    virtual bool PeerAlive(uint64_t peer) = 0;

    // lobbies. Results come back as events. Lobby search only returns lobbies with our tag + version key.
    virtual void LobbyCreate(int maxMembers) = 0;
    virtual void LobbyJoin(uint64_t lobby) = 0;
    virtual void LobbyLeave(uint64_t lobby) = 0;
    virtual void LobbyRequestList() = 0;
    virtual void LobbyRequestData(uint64_t lobby) = 0;
    virtual bool LobbySetData(uint64_t lobby, const char* key, const std::string& value) = 0;
    virtual std::string LobbyGetData(uint64_t lobby, const char* key) = 0;
    virtual int LobbyMembers(uint64_t lobby, uint64_t* out, int cap) = 0;
    virtual int LobbyMaxMembers(uint64_t lobby) = 0;
    virtual uint64_t LobbyOwner(uint64_t lobby) = 0;
    virtual bool LobbySetOwner(uint64_t lobby, uint64_t user) = 0;
    virtual void LobbySetJoinable(uint64_t lobby, bool joinable) = 0;
    // CoopSync 2026-12-23: per-member data (each member writes its own, everyone reads; Steam lobby member data)
    virtual void LobbySetMemberData(uint64_t lobby, const char* key, const std::string& value) = 0;
    virtual std::string LobbyGetMemberData(uint64_t lobby, uint64_t user, const char* key) = 0;

    // social
    virtual bool IsFriend(uint64_t id) = 0;
    virtual void ShowInviteOverlay(uint64_t lobby) = 0;           // Local: invites every other instance
    virtual void ShowOverlay(const char* dialog, uint64_t user) = 0;  // "friends", "steamid", ...
    virtual void SetRichPresence(const char* key, const char* value) = 0;

    virtual bool PollEvent(PlatformEvent* e) = 0;
};

IPlatform* CreateLocalPlatform();
IPlatform* CreateSteamPlatform();  // nullptr when built without the Steamworks SDK
int LocalClaimSlot(int hint);      // Local: claim an instance slot early (DllMain); returns the slot or -1
