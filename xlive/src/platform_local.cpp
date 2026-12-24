// LocalPlatform: several LP2 instances on one PC (Backend=Local). No Steam.
//   identities + lobbies: shared memory "Local\LPCNet_Local_v3" (8 instance slots, 8 lobbies), guarded by a mutex
//   (v3, CoopSync 2026-12-23: + one member-data block per slot; a new name, so a v2 build on the same PC can't clash)
//   datagrams: one UDP socket per instance on 127.0.0.1:<ephemeral>; the port is published in the slot
//   invites: "invite" writes the lobby into every other instance's inbox; that instance acts as if its player
//            accepted a Steam invite (JoinRequested). That exercises the whole invite path on one PC.
// Dead instances (process gone) are reaped: slot freed, removed from lobbies, ownership handed on.
#include "common.h"
#include "platform.h"
#include <deque>
#include <map>
#include <cstdio>

namespace {
const DWORD kMagic = 0x4C504E33;  // 'LPN3' (v2: heartbeat + invite time; v3: member data)
const DWORD kBeatTimeout = 10000;  // a slot whose process stops ticking (hung, WER-suspended) is reaped after 10 s
const DWORD kInviteTtl = 10000;    // invites older than this are ignored
const int kSlots = 8, kLobbies = 8, kData = 4096;

struct LSlot {
    DWORD pid, inUse;
    uint64_t id;
    WORD udpPort, pad;
    char name[32];
    DWORD inviteSeq;
    uint64_t inviteLobby, inviteFrom;
    char presence[128];
    DWORD beat;        // GetTickCount of the owner's last sign of life (rx thread + frame)
    DWORD inviteTick;  // when the pending invite was sent
    uint64_t mdataLobby;   // v3: the lobby the member data below belongs to
    char mdata[512];       // v3: "key=value\n"... (the slot's own lobby member data)
};
struct LLobby {
    uint64_t id, owner;
    DWORD members;  // bit per slot
    DWORD maxMembers, joinable, dataSeq;
    char data[kData];  // "key=value\n"...
};
struct LShared {
    DWORD magic, version, lobbyCounter, pad;
    LSlot slot[kSlots];
    LLobby lobby[kLobbies];
};

HANDLE g_map, g_mutex;
LShared* g_sh;
int g_slot = -1;

bool PidAlive(DWORD pid) {
    if (!pid) return false;
    if (pid == GetCurrentProcessId()) return true;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    DWORD code = 0;
    bool alive = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
    CloseHandle(h);
    return alive;
}

struct Lock {
    Lock() { WaitForSingleObject(g_mutex, 2000); }
    ~Lock() { ReleaseMutex(g_mutex); }
};

bool OpenShared() {
    if (g_sh) return true;
    g_mutex = CreateMutexW(nullptr, FALSE, L"Local\\LPCNet_Local_v3_mutex");
    g_map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(LShared), L"Local\\LPCNet_Local_v3");
    if (!g_map || !g_mutex) return false;
    g_sh = (LShared*)MapViewOfFile(g_map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(LShared));
    if (!g_sh) return false;
    Lock l;
    if (g_sh->magic != kMagic) { memset(g_sh, 0, sizeof(*g_sh)); g_sh->magic = kMagic; g_sh->version = 1; }
    return true;
}

uint64_t SlotId(int i) { return 0x0110000100000000ULL | (0x00A00000u + (uint32_t)i + 1); }
int SlotOf(uint64_t id) {
    for (int i = 0; i < kSlots; i++)
        if (g_sh->slot[i].inUse && g_sh->slot[i].id == id) return i;
    return -1;
}

void Reap() {  // call with the lock held
    for (int i = 0; i < kSlots; i++) {
        LSlot& s = g_sh->slot[i];
        if (s.inUse && (!PidAlive(s.pid) || (s.pid != GetCurrentProcessId() && GetTickCount() - s.beat > kBeatTimeout)))
            memset(&s, 0, sizeof(s));
    }
    for (int j = 0; j < kLobbies; j++) {
        LLobby& L = g_sh->lobby[j];
        if (!L.id) continue;
        for (int i = 0; i < kSlots; i++)
            if ((L.members & (1u << i)) && !g_sh->slot[i].inUse) L.members &= ~(1u << i);
        if (!L.members) { memset(&L, 0, sizeof(L)); continue; }
        if (SlotOf(L.owner) < 0 || !(L.members & (1u << SlotOf(L.owner))))
            for (int i = 0; i < kSlots; i++)
                if (L.members & (1u << i)) { L.owner = g_sh->slot[i].id; L.dataSeq++; break; }
    }
}

LLobby* FindLobby(uint64_t id) {
    for (int j = 0; j < kLobbies; j++)
        if (g_sh->lobby[j].id && g_sh->lobby[j].id == id) return &g_sh->lobby[j];
    return nullptr;
}

// coopdoor 2026-12-23: a value's own line breaks are stored as 0x1F (one "key=value" line each): the host's rules
// ("Key=Value\n..." lines) used to end at their first line break, so a Local guest got only the first rule
std::string GetKV(const char* data, const char* key) {
    size_t kl = strlen(key);
    for (const char* p = data; *p;) {
        const char* e = strchr(p, '\n');
        if (!e) break;
        if ((size_t)(e - p) > kl && !strncmp(p, key, kl) && p[kl] == '=') {
            std::string v(p + kl + 1, e);
            for (char& c : v) if (c == '\x1F') c = '\n';
            return v;
        }
        p = e + 1;
    }
    return std::string();
}
bool SetKV(char* data, const char* key, const std::string& val) {
    std::string out;
    size_t kl = strlen(key);
    for (const char* p = data; *p;) {
        const char* e = strchr(p, '\n');
        if (!e) break;
        if (!((size_t)(e - p) > kl && !strncmp(p, key, kl) && p[kl] == '=')) out.append(p, e + 1);
        p = e + 1;
    }
    out += key;
    out += '=';
    for (char c : val) out += c == '\n' ? '\x1F' : c;
    out += '\n';
    if (out.size() >= kData) return false;
    memcpy(data, out.c_str(), out.size() + 1);
    return true;
}
}  // namespace

int LocalClaimSlot(int hint) {
    if (g_slot >= 0) return g_slot;
    if (!OpenShared()) return -1;
    Lock l;
    Reap();
    int pick = -1;
    if (hint >= 0 && hint < kSlots && !g_sh->slot[hint].inUse) pick = hint;
    for (int i = 0; pick < 0 && i < kSlots; i++)
        if (!g_sh->slot[i].inUse) pick = i;
    if (pick < 0) return -1;
    LSlot& s = g_sh->slot[pick];
    memset(&s, 0, sizeof(s));
    s.inUse = 1;
    s.pid = GetCurrentProcessId();
    s.id = SlotId(pick);
    s.beat = GetTickCount();
    char user[24] = "Player";
    DWORD n = sizeof(user);
    GetUserNameA(user, &n);
    _snprintf_s(s.name, _TRUNCATE, "%.10s #%d", user, pick + 1);
    g_slot = pick;
    return pick;
}

class LocalPlatform : public IPlatform {
    SOCKET sock_ = INVALID_SOCKET;
    std::deque<PlatformEvent> ev_;
    std::map<uint64_t, DWORD> joined_;        // lobby -> members bitmask last seen
    std::map<uint64_t, DWORD> seq_;           // lobby -> dataSeq last seen
    DWORD inviteSeen_ = 0, lastReap_ = 0;
    CRITICAL_SECTION evLock_;

    void Push(PlatformEvent e) { EnterCriticalSection(&evLock_); ev_.push_back(std::move(e)); LeaveCriticalSection(&evLock_); }
    LSlot& Me() { return g_sh->slot[g_slot]; }

public:
    LocalPlatform() { InitializeCriticalSection(&evLock_); }
    const char* Name() override { return "Local"; }
    bool Init() override {
        if (LocalClaimSlot(g_cfg.localSlotHint) < 0) { Logf("local: no free instance slot (8 max)"); return false; }
        WSADATA wd;
        WSAStartup(0x202, &wd);
        sock_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        sockaddr_in a = {};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (sock_ == INVALID_SOCKET || bind(sock_, (sockaddr*)&a, sizeof(a))) {
            Logf("local: UDP socket failed (%d)", WSAGetLastError());
            return false;
        }
        int al = sizeof(a);
        getsockname(sock_, (sockaddr*)&a, &al);
        int big = 1 << 20;
        setsockopt(sock_, SOL_SOCKET, SO_RCVBUF, (char*)&big, sizeof(big));
        {
            Lock l;
            Me().udpPort = ntohs(a.sin_port);
            inviteSeen_ = Me().inviteSeq;
        }
        Logf("local: instance slot %d, id %016llx, name '%s', udp 127.0.0.1:%u", g_slot, Me().id, Me().name,
             Me().udpPort);
        return true;
    }
    void Shutdown() override {}

    void Frame() override {
        DWORD now = GetTickCount();
        Lock l;
        Me().beat = now;
        if (now - lastReap_ > 1000) { lastReap_ = now; Reap(); }
        // membership and data changes of the lobbies we are in
        for (auto it = joined_.begin(); it != joined_.end();) {
            LLobby* L = FindLobby(it->first);
            DWORD now_m = L ? L->members : 0;
            DWORD diff = now_m ^ it->second;
            for (int i = 0; i < kSlots; i++) {
                if (!(diff & (1u << i)) || i == g_slot) continue;
                PlatformEvent e;
                e.type = (now_m & (1u << i)) ? PEvt::MemberJoined : PEvt::MemberLeft;
                e.lobby = it->first;
                e.user = SlotId(i);
                Push(e);
            }
            it->second = now_m;
            if (L && L->dataSeq != seq_[it->first]) {
                seq_[it->first] = L->dataSeq;
                PlatformEvent e;
                e.type = PEvt::LobbyData;
                e.lobby = it->first;
                Push(e);
            }
            if (!L || !(now_m & (1u << g_slot))) it = joined_.erase(it);
            else ++it;
        }
        if (Me().inviteSeq != inviteSeen_) {
            inviteSeen_ = Me().inviteSeq;
            int from = SlotOf(Me().inviteFrom);
            if (now - Me().inviteTick > kInviteTtl || from < 0 || from == g_slot) {
                Logf("local: ignored an invite (stale or from a dead instance)");
                return;
            }
            PlatformEvent e;
            e.type = PEvt::JoinRequested;
            e.lobby = Me().inviteLobby;
            e.user = Me().inviteFrom;
            Push(e);
        }
    }

    uint64_t SelfId() override { return SlotId(g_slot); }
    std::string SelfName() override { return Me().name; }
    std::string PeerName(uint64_t id) override {
        Lock l;
        int s = SlotOf(id);
        return s < 0 ? "?" : g_sh->slot[s].name;
    }

    bool Send(uint64_t peer, const void* data, int len) override {
        WORD port;
        {
            Lock l;
            int s = SlotOf(peer);
            if (s < 0) return false;
            port = g_sh->slot[s].udpPort;
        }
        sockaddr_in a = {};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port = htons(port);
        return sendto(sock_, (const char*)data, len, 0, (sockaddr*)&a, sizeof(a)) == len;
    }
    int Recv(uint64_t* from, void* buf, int cap, int timeoutMs) override {
        Me().beat = GetTickCount();  // rx thread: alive even while the game thread is loading
        fd_set fs;
        FD_ZERO(&fs);
        FD_SET(sock_, &fs);
        timeval tv = {timeoutMs / 1000, (timeoutMs % 1000) * 1000};
        if (select(0, &fs, nullptr, nullptr, &tv) <= 0) return -1;
        sockaddr_in a = {};
        int al = sizeof(a);
        int n = recvfrom(sock_, (char*)buf, cap, 0, (sockaddr*)&a, &al);
        if (n <= 0) return -1;
        WORD port = ntohs(a.sin_port);
        Lock l;
        for (int i = 0; i < kSlots; i++)
            if (g_sh->slot[i].inUse && g_sh->slot[i].udpPort == port) { *from = g_sh->slot[i].id; return n; }
        return -1;  // not from an instance we know
    }
    int BroadcastPeers(uint64_t* out, int cap) override {
        Lock l;
        int n = 0;
        for (int i = 0; i < kSlots && n < cap; i++)
            if (i != g_slot && g_sh->slot[i].inUse && g_sh->slot[i].udpPort) out[n++] = g_sh->slot[i].id;
        return n;
    }
    int PingMs(uint64_t) override { return 1; }
    bool PeerAlive(uint64_t id) override {
        Lock l;
        int s = SlotOf(id);
        return s >= 0 && PidAlive(g_sh->slot[s].pid);
    }

    void LobbyCreate(int maxMembers) override {
        PlatformEvent e;
        e.type = PEvt::LobbyCreated;
        {
            Lock l;
            Reap();
            LLobby* L = nullptr;
            for (int j = 0; j < kLobbies && !L; j++)
                if (!g_sh->lobby[j].id) L = &g_sh->lobby[j];
            if (L) {
                memset(L, 0, sizeof(*L));
                L->id = 0x0186000000000000ULL | ++g_sh->lobbyCounter;
                L->owner = SelfId();
                L->members = 1u << g_slot;
                L->maxMembers = maxMembers > 0 ? maxMembers : 4;
                L->joinable = 1;
                SetKV(L->data, "tag", g_cfg.lobbyTag);
                SetKV(L->data, "ver", g_cfg.versionKey);
                e.lobby = L->id;
                joined_[L->id] = L->members;
                seq_[L->id] = L->dataSeq;
            }
            e.ok = L != nullptr;
        }
        Push(e);
    }
    void LobbyJoin(uint64_t id) override {
        PlatformEvent e;
        e.type = PEvt::LobbyEntered;
        e.lobby = id;
        {
            Lock l;
            LLobby* L = FindLobby(id);
            int count = 0;
            for (int i = 0; L && i < kSlots; i++) count += (L->members >> i) & 1;
            e.ok = L && (L->members & (1u << g_slot) || (L->joinable && count < (int)L->maxMembers));
            if (e.ok) {
                L->members |= 1u << g_slot;
                joined_[id] = L->members;
                seq_[id] = L->dataSeq;
            }
        }
        Push(e);
    }
    void LobbyLeave(uint64_t id) override {
        Lock l;
        LLobby* L = FindLobby(id);
        joined_.erase(id);
        if (!L) return;
        L->members &= ~(1u << g_slot);
        if (L->owner == SelfId()) L->owner = 0;
        Reap();  // frees an empty lobby, hands ownership on
    }
    void LobbyRequestList() override {
        PlatformEvent e;
        e.type = PEvt::LobbyList;
        {
            Lock l;
            Reap();
            for (int j = 0; j < kLobbies; j++) {
                LLobby& L = g_sh->lobby[j];
                if (L.id && L.joinable && GetKV(L.data, "tag") == g_cfg.lobbyTag && GetKV(L.data, "ver") == g_cfg.versionKey)
                    e.lobbies.push_back(L.id);
            }
        }
        Push(e);
    }
    void LobbyRequestData(uint64_t id) override {
        PlatformEvent e;
        e.type = PEvt::LobbyData;
        e.lobby = id;
        Push(e);
    }
    bool LobbySetData(uint64_t id, const char* key, const std::string& value) override {
        Lock l;
        LLobby* L = FindLobby(id);
        if (!L || L->owner != SelfId()) return false;
        if (GetKV(L->data, key) == value) return true;
        bool ok = SetKV(L->data, key, value);
        L->dataSeq++;
        return ok;
    }
    std::string LobbyGetData(uint64_t id, const char* key) override {
        Lock l;
        LLobby* L = FindLobby(id);
        return L ? GetKV(L->data, key) : std::string();
    }
    void LobbySetMemberData(uint64_t id, const char* key, const std::string& value) override {
        Lock l;
        LSlot& m = Me();
        if (m.mdataLobby != id) { m.mdataLobby = id; m.mdata[0] = 0; }
        if (GetKV(m.mdata, key) == value) return;
        char tmp[kData] = {};
        strncpy_s(tmp, m.mdata, _TRUNCATE);
        if (SetKV(tmp, key, value) && strlen(tmp) < sizeof(m.mdata)) strncpy_s(m.mdata, tmp, _TRUNCATE);
    }
    std::string LobbyGetMemberData(uint64_t id, uint64_t user, const char* key) override {
        Lock l;
        int s = SlotOf(user);
        if (s < 0 || g_sh->slot[s].mdataLobby != id) return std::string();
        return GetKV(g_sh->slot[s].mdata, key);
    }
    int LobbyMembers(uint64_t id, uint64_t* out, int cap) override {
        Lock l;
        LLobby* L = FindLobby(id);
        int n = 0;
        for (int i = 0; L && i < kSlots; i++)
            if (L->members & (1u << i)) {
                if (out && n < cap) out[n] = SlotId(i);
                n++;
            }
        return out ? (n < cap ? n : cap) : n;
    }
    int LobbyMaxMembers(uint64_t id) override { Lock l; LLobby* L = FindLobby(id); return L ? (int)L->maxMembers : 0; }
    uint64_t LobbyOwner(uint64_t id) override { Lock l; LLobby* L = FindLobby(id); return L ? L->owner : 0; }
    bool LobbySetOwner(uint64_t id, uint64_t user) override {
        Lock l;
        LLobby* L = FindLobby(id);
        int s = SlotOf(user);
        if (!L || L->owner != SelfId() || s < 0 || !(L->members & (1u << s))) return false;
        L->owner = user;
        L->dataSeq++;
        return true;
    }
    void LobbySetJoinable(uint64_t id, bool j) override {
        Lock l;
        LLobby* L = FindLobby(id);
        if (L && L->owner == SelfId()) L->joinable = j;
    }

    bool IsFriend(uint64_t) override { return true; }
    void ShowInviteOverlay(uint64_t lobby) override {
        Lock l;
        int n = 0;
        for (int i = 0; i < kSlots; i++) {
            if (i == g_slot || !g_sh->slot[i].inUse) continue;
            g_sh->slot[i].inviteLobby = lobby;
            g_sh->slot[i].inviteFrom = SelfId();
            g_sh->slot[i].inviteTick = GetTickCount();
            g_sh->slot[i].inviteSeq++;
            n++;
        }
        Logf("local: invite to lobby %016llx sent to %d other instance(s) (they accept automatically)", lobby, n);
    }
    void ShowOverlay(const char* dialog, uint64_t user) override {
        Logf("local: overlay '%s' %016llx (no overlay without Steam)", dialog, user);
    }
    void SetRichPresence(const char* key, const char* value) override {
        Lock l;
        _snprintf_s(Me().presence, _TRUNCATE, "%s=%s", key, value);
        Logf("local: rich presence %s = %s", key, value);
    }
    bool PollEvent(PlatformEvent* e) override {
        EnterCriticalSection(&evLock_);
        bool any = !ev_.empty();
        if (any) { *e = std::move(ev_.front()); ev_.pop_front(); }
        LeaveCriticalSection(&evLock_);
        return any;
    }
};

IPlatform* CreateLocalPlatform() { return new LocalPlatform(); }
