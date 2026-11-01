// GFWL (xlive) types and constants we need, written from the public XDK documentation. 32-bit layout.
#pragma once
#include <winsock2.h>
#include <windows.h>
#include <cstdint>

typedef uint64_t XUID;


#pragma pack(push, 1)
struct XNADDR {            // 36 bytes
    IN_ADDR ina;           // LAN address
    IN_ADDR inaOnline;     // online (NAT) address
    WORD wPortOnline;      // online port (network order)
    BYTE abEnet[6];        // MAC address
    BYTE abOnline[20];     // online identity (we keep the 64-bit peer id in the first 8 bytes)
};
#pragma pack(pop)
static_assert(sizeof(XNADDR) == 36, "XNADDR");

struct XNKID { BYTE ab[8]; };
struct XNKEY { BYTE ab[16]; };
struct XSESSION_INFO { XNKID sessionID; XNADDR hostAddress; XNKEY keyExchangeKey; };
static_assert(sizeof(XSESSION_INFO) == 60, "XSESSION_INFO");

struct XOVERLAPPED;
typedef void(WINAPI* PXOVERLAPPED_COMPLETION_ROUTINE)(DWORD dwErrorCode, DWORD dwNumberOfBytesTransfered,
                                                       XOVERLAPPED* pOverlapped);
struct XOVERLAPPED {
    ULONG_PTR InternalLow;   // status (ERROR_IO_PENDING while running)
    ULONG_PTR InternalHigh;  // result
    ULONG_PTR InternalContext;
    HANDLE hEvent;
    PXOVERLAPPED_COMPLETION_ROUTINE pCompletionRoutine;
    DWORD_PTR dwCompletionContext;
    DWORD dwExtendedError;
};
static_assert(sizeof(XOVERLAPPED) == 28, "XOVERLAPPED");

enum XUSER_SIGNIN_STATE { eXUserSigninState_NotSignedIn = 0, eXUserSigninState_SignedInLocally = 1,
                          eXUserSigninState_SignedInToLive = 2 };
struct XUSER_SIGNIN_INFO {
    XUID xuid;
    DWORD dwInfoFlags;
    XUSER_SIGNIN_STATE UserSigninState;
    DWORD dwGuestNumber;
    DWORD dwSponsorUserIndex;
    CHAR szUserName[16];
};
static_assert(sizeof(XUSER_SIGNIN_INFO) == 40, "XUSER_SIGNIN_INFO");
#define XUSER_INFO_FLAG_LIVE_ENABLED 0x00000001
#define XUSER_INFO_FLAG_GUEST 0x00000002
// XDK values (were swapped before 2026-10-31 20:20; the dummy returns its offline e000... XUID for 2)
#define XUSER_GET_SIGNIN_INFO_ONLINE_XUID_ONLY 0x00000001
#define XUSER_GET_SIGNIN_INFO_OFFLINE_XUID_ONLY 0x00000002
#define XUSER_NAME_SIZE 16
#define XUSER_MAX_COUNT 4
#define XUSER_INDEX_NONE 0x000000FE

struct XUSER_DATA {
    BYTE type;
    union {
        LONG nData;
        LONGLONG i64Data;
        double dblData;
        struct { DWORD cbData; LPWSTR pwszData; } string;
        float fData;
        struct { DWORD cbData; PBYTE pbData; } binary;
        FILETIME ftData;
    };
};
static_assert(sizeof(XUSER_DATA) == 16, "XUSER_DATA");
#define XUSER_DATA_TYPE_CONTEXT 0
#define XUSER_DATA_TYPE_INT32 1
#define XUSER_DATA_TYPE_INT64 2
#define XUSER_DATA_TYPE_DOUBLE 3
#define XUSER_DATA_TYPE_UNICODE 4
#define XUSER_DATA_TYPE_FLOAT 5
#define XUSER_DATA_TYPE_BINARY 6
#define XUSER_DATA_TYPE_DATETIME 7
#define XUSER_DATA_TYPE_NULL 0xFF
struct XUSER_PROPERTY { DWORD dwPropertyId; XUSER_DATA value; };
static_assert(sizeof(XUSER_PROPERTY) == 24, "XUSER_PROPERTY (LP2: stride 0x18, value at +16, FUN_0040C100)");
struct XUSER_CONTEXT { DWORD dwContextId; DWORD dwValue; };

struct XSESSION_SEARCHRESULT {
    XSESSION_INFO info;
    DWORD dwOpenPublicSlots, dwOpenPrivateSlots, dwFilledPublicSlots, dwFilledPrivateSlots;
    DWORD cProperties, cContexts;
    XUSER_PROPERTY* pProperties;
    XUSER_CONTEXT* pContexts;
};
static_assert(sizeof(XSESSION_SEARCHRESULT) == 92, "XSESSION_SEARCHRESULT");
struct XSESSION_SEARCHRESULT_HEADER { DWORD dwSearchResults; XSESSION_SEARCHRESULT* pResults; };

struct XSESSION_REGISTRANT { ULONGLONG qwMachineID; DWORD bTrustworthiness; DWORD bNumUsers; XUID* rgUsers; };
struct XSESSION_REGISTRATION_RESULTS { DWORD wNumRegistrants; XSESSION_REGISTRANT* rgRegistrants; };

// LP2 passes exactly 84 bytes for XINVITE_INFO (FUN_004047C0: 0x54 bytes of stack, return address right after).
// With natural packing the struct is 88; writing 88 zeroed the return address (crash 2026-10-31 20:03). So: pack 4.
#pragma pack(push, 4)
struct XINVITE_INFO { XUID xuidInviter; XUID xuidInvitee; DWORD dwTitleID; XSESSION_INFO hostInfo; BOOL fFromGameInvite; };
#pragma pack(pop)
static_assert(sizeof(XINVITE_INFO) == 84, "XINVITE_INFO (LP2 stack buffer is 84 bytes)");
static_assert(sizeof(XSESSION_REGISTRANT) == 24, "XSESSION_REGISTRANT");
static_assert(sizeof(XUSER_SIGNIN_INFO) == 40, "XUSER_SIGNIN_INFO");

struct XNQOSINFO {
    BYTE bFlags, bReserved;
    WORD cProbesXmit, cProbesRecv, cbData;
    BYTE* pbData;
    WORD wRttMinInMsecs, wRttMedInMsecs;
    DWORD dwUpBitsPerSec, dwDnBitsPerSec;
};
static_assert(sizeof(XNQOSINFO) == 24, "XNQOSINFO");
struct XNQOS { UINT cxnqos; UINT cxnqosPending; XNQOSINFO axnqosinfo[1]; };
#define XNET_XNQOSINFO_COMPLETE 0x01
#define XNET_XNQOSINFO_TARGET_CONTACTED 0x02
#define XNET_XNQOSINFO_TARGET_DISABLED 0x04
#define XNET_XNQOSINFO_DATA_RECEIVED 0x08
#define XNET_QOS_LISTEN_ENABLE 0x01
#define XNET_QOS_LISTEN_DISABLE 0x02
#define XNET_QOS_LISTEN_SET_DATA 0x04
#define XNET_QOS_LISTEN_SET_BITSPERSEC 0x08
#define XNET_QOS_LISTEN_RELEASE 0x10

// XNetGetTitleXnAddr flags
#define XNET_GET_XNADDR_PENDING 0x0000
#define XNET_GET_XNADDR_NONE 0x0001
#define XNET_GET_XNADDR_ETHERNET 0x0002
#define XNET_GET_XNADDR_STATIC 0x0004
#define XNET_GET_XNADDR_DHCP 0x0008
#define XNET_GET_XNADDR_GATEWAY 0x0020
#define XNET_GET_XNADDR_DNS 0x0040
#define XNET_GET_XNADDR_ONLINE 0x0080
#define XNET_CONNECT_STATUS_IDLE 0
#define XNET_CONNECT_STATUS_PENDING 1
#define XNET_CONNECT_STATUS_CONNECTED 2
#define XNET_CONNECT_STATUS_LOST 3
#define XNET_ETHERNET_LINK_ACTIVE 0x01
#define XNET_ETHERNET_LINK_100MBPS 0x02
#define XNET_ETHERNET_LINK_FULL_DUPLEX 0x08
#define XNET_XNADDR_PLATFORM_WINPC 2
#define XNET_OPTID_STARTUP_PARAMS 1
#define XONLINE_NAT_OPEN 1

// XNKID kinds (top 3 bits of ab[0])
#define XNET_XNKID_MASK 0xE0
#define XNET_XNKID_SYSTEM_LINK 0x00
#define XNET_XNKID_SYSTEM_LINK_XPLAT 0x40
#define XNET_XNKID_ONLINE_PEER 0x80

#define IPPROTO_VDP 254

// XSessionCreate flags
#define XSESSION_CREATE_HOST 0x00000001
#define XSESSION_CREATE_USES_PRESENCE 0x00000002
#define XSESSION_CREATE_USES_STATS 0x00000004
#define XSESSION_CREATE_USES_MATCHMAKING 0x00000008
#define XSESSION_CREATE_USES_ARBITRATION 0x00000010
#define XSESSION_CREATE_USES_PEER_NETWORK 0x00000020

// Notifications: XNID(version, area, index) = area<<25 | version<<16 | index
#define X_CONTEXT_PRESENCE 0x00008001
#define X_CONTEXT_GAME_TYPE 0x0000800A
#define X_CONTEXT_GAME_MODE 0x0000800B
#define X_CONTEXT_GAME_TYPE_STANDARD 1
#define XNOTIFY_SYSTEM 0x00000001
#define XNOTIFY_LIVE 0x00000002
#define XNOTIFY_FRIENDS 0x00000004
#define XNID_AREA(id) (((id) >> 25) & 0x3F)
#define XN_SYS_SIGNINCHANGED 0x0000000A
#define XN_LIVE_CONNECTIONCHANGED 0x02000001
#define XN_LIVE_INVITE_ACCEPTED 0x02000002
#define XN_LIVE_LINK_STATE_CHANGED 0x02000003

#ifndef ERROR_IO_PENDING
#define ERROR_IO_PENDING 997
#endif
#define XONLINE_E_SESSION_NOT_FOUND 0x80155206
#define XONLINE_E_SESSION_FULL 0x80155209
