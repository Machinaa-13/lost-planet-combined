"""Generates src/xlive.def and src/ordinals.inc for our xlive.dll proxy.

Inputs (read-only):
  game/LP2/xlive_dummy.dll (or game/LP2/xlive.dll if not installed yet): the community dummy. Its export table
      says which ordinals exist (163 filled slots out of 5377).
  game/LP2/xlive.pdb (optional): the dummy's PDB. Its public symbols (name@stackbytes at each export's address)
      are used to cross-check the ordinal->name table below. Folded functions share an address, so a check passes
      when our name is among the names at that address.

The ordinal->name table is the public xlive.lib mapping (as used by xliveless / xlivelessness). Stack bytes are
from the public XDK prototypes (storage sizes also checked against LP2's call sites, 0x418eb1 etc.), so a wrapper pops what LP2 pushed even where the dummy declares fewer (see report).

Usage: python tools/gen_def.py [--check]   (stdlib only)
"""
import os, re, struct, sys, collections

HERE = os.path.dirname(os.path.abspath(__file__))
PROJ = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import xlive_paths  # noqa: E402
GAME = xlive_paths.game()   # LPC_GAME_DIR, else game\\LP2 of a folder above (a worktree can lie deeper than work-<Name>)

# ordinal: (name, stack bytes per XDK prototype, category). Category "wrap" = network/session/user/ui ordinal that LP2
# imports and that our DLL implements (logs, then dummy or emulation). Everything else is a .def forwarder.
TABLE = {
    1: ("XWSAStartup", 8), 2: ("XWSACleanup", 0), 3: ("XSocketCreate", 12), 4: ("XSocketClose", 4),
    5: ("XSocketShutdown", 8), 6: ("XSocketIOCTLSocket", 12), 7: ("XSocketSetSockOpt", 20),
    8: ("XSocketGetSockOpt", 20), 9: ("XSocketGetSockName", 12), 10: ("XSocketGetPeerName", 12),
    11: ("XSocketBind", 12), 12: ("XSocketConnect", 12), 13: ("XSocketListen", 8), 14: ("XSocketAccept", 12),
    15: ("XSocketSelect", 20), 18: ("XSocketRecv", 16), 20: ("XSocketRecvFrom", 24), 22: ("XSocketSend", 16),
    24: ("XSocketSendTo", 24), 25: ("XWSASendTo", 36), 26: ("XSocketInet_Addr", 4), 27: ("XWSAGetLastError", 0),
    34: ("XWSAFDIsSet", 8), 38: ("XSocketNTOHS", 4), 40: ("XSocketHTONS", 4),
    51: ("XNetStartup", 4), 52: ("XNetCleanup", 0), 53: ("XNetRandom", 8), 55: ("XNetRegisterKey", 8),
    56: ("XNetUnregisterKey", 4), 57: ("XNetXnAddrToInAddr", 12), 60: ("XNetInAddrToXnAddr", 12),
    62: ("XNetInAddrToString", 12), 63: ("XNetUnregisterInAddr", 4), 64: ("XNetXnAddrToMachineId", 8),
    65: ("XNetConnect", 4), 66: ("XNetGetConnectStatus", 4), 67: ("XNetDnsLookup", 12), 68: ("XNetDnsRelease", 4),
    69: ("XNetQosListen", 20), 70: ("XNetQosLookup", 48), 71: ("XNetQosServiceLookup", 12),
    72: ("XNetQosRelease", 4), 73: ("XNetGetTitleXnAddr", 4), 75: ("XNetGetEthernetLinkStatus", 0),
    76: ("XNetGetBroadcastVersionStatus", 4), 78: ("XNetGetOpt", 12), 82: ("XNetGetXnAddrPlatform", 8),
    83: ("XNetGetSystemLinkPort", 4), 84: ("XNetSetSystemLinkPort", 4),
    651: ("XNotifyGetNext", 16), 1082: ("XGetOverlappedExtendedError", 4), 1083: ("XGetOverlappedResult", 12),
    5000: ("XLiveInitialize", 4), 5001: ("XLiveInput", 4), 5002: ("XLiveRender", 0), 5003: ("XLiveUninitialize", 0),
    5006: ("XLiveOnDestroyDevice", 0), 5007: ("XLiveOnResetDevice", 4), 5008: ("XHVCreateEngine", 12),
    5016: ("XLivePBufferAllocate", 8), 5017: ("XLivePBufferFree", 4), 5018: ("XLivePBufferGetByte", 12),
    5019: ("XLivePBufferSetByte", 12), 5020: ("XLivePBufferGetDWORD", 12), 5021: ("XLivePBufferSetDWORD", 12),
    5022: ("XLiveGetUpdateInformation", 4), 5024: ("XLiveUpdateSystem", 4), 5030: ("XLivePreTranslateMessage", 4),
    5031: ("XLiveSetDebugLevel", 8), 5034: ("XLiveProtectData", 20), 5035: ("XLiveUnprotectData", 20),
    5036: ("XLiveCreateProtectedDataContext", 8), 5037: ("XLiveQueryProtectedDataInformation", 8),
    5038: ("XLiveCloseProtectedDataContext", 4),
    5206: ("XShowMessagesUI", 4), 5208: ("XShowGameInviteUI", 16), 5209: ("XShowMessageComposeUI", 16),
    5210: ("XShowFriendRequestUI", 12), 5214: ("XShowPlayerReviewUI", 12), 5215: ("XShowGuideUI", 4),
    5216: ("XShowKeyboardUI", 32),
    5230: ("XLocatorServerAdvertise", 60), 5231: ("XLocatorServerUnAdvertise", 8),
    5233: ("XLocatorGetServiceProperty", 16), 5234: ("XLocatorCreateServerEnumerator", 40),
    5235: ("XLocatorCreateServerEnumeratorByIDs", 32), 5236: ("XLocatorServiceInitialize", 8),
    5237: ("XLocatorServiceUnInitialize", 4), 5238: ("XLocatorCreateKey", 8),
    5250: ("XShowAchievementsUI", 4), 5251: ("XCloseHandle", 4), 5252: ("XShowGamerCardUI", 12),
    5254: ("XCancelOverlapped", 4), 5256: ("XEnumerate", 20), 5260: ("XShowSigninUI", 8),
    5261: ("XUserGetXUID", 8), 5262: ("XUserGetSigninState", 4), 5263: ("XUserGetName", 12),
    5264: ("XUserAreUsersFriends", 20), 5265: ("XUserCheckPrivilege", 12), 5266: ("XShowMessageBoxUI", 36),
    5267: ("XUserGetSigninInfo", 12), 5270: ("XNotifyCreateListener", 8), 5275: ("XShowFriendsUI", 4),
    5276: ("XUserSetProperty", 16), 5277: ("XUserSetContext", 12), 5278: ("XUserWriteAchievements", 12),
    5280: ("XUserCreateAchievementEnumerator", 36), 5281: ("XUserReadStats", 32),
    5284: ("XUserCreateStatsEnumeratorByRank", 28), 5286: ("XUserCreateStatsEnumeratorByXuid", 32),
    5289: ("XUserGetContext", 12), 5293: ("XUserSetPropertyEx", 20), 5294: ("XLivePBufferGetByteArray", 16),
    5295: ("XLivePBufferSetByteArray", 16), 5297: ("XLiveInitializeEx", 8),
    5300: ("XSessionCreate", 32), 5303: ("XStringVerify", 28), 5304: ("XStorageUploadFromMemoryGetProgress", 16),
    5305: ("XStorageUploadFromMemory", 20), 5306: ("XStorageEnumerate", 28),
    5307: ("XStorageDownloadToMemoryGetProgress", 16), 5308: ("XStorageDelete", 12),
    5309: ("XStorageBuildServerPathByXuid", 32), 5310: ("XOnlineStartup", 0), 5311: ("XOnlineCleanup", 0),
    5312: ("XFriendsCreateEnumerator", 20), 5314: ("XUserMuteListQuery", 16), 5315: ("XInviteGetAcceptedInfo", 8),
    5316: ("XInviteSend", 20), 5317: ("XSessionWriteStats", 24), 5318: ("XSessionStart", 12),
    5319: ("XSessionSearchEx", 44), 5320: ("XSessionSearchByID", 24), 5321: ("XSessionSearch", 40),
    5322: ("XSessionModify", 20), 5323: ("XSessionMigrateHost", 16), 5324: ("XOnlineGetNatType", 0),
    5325: ("XSessionLeaveLocal", 16), 5326: ("XSessionJoinRemote", 20), 5327: ("XSessionJoinLocal", 20),
    5328: ("XSessionGetDetails", 16), 5330: ("XSessionDelete", 8), 5331: ("XUserReadProfileSettings", 28),
    5332: ("XSessionEnd", 8), 5333: ("XSessionArbitrationRegister", 28), 5336: ("XSessionLeaveRemote", 16),
    5337: ("XUserWriteProfileSettings", 16), 5339: ("XUserReadProfileSettingsByXuid", 36),
    5344: ("XStorageBuildServerPath", 28), 5345: ("XStorageDownloadToMemory", 28),
    5346: ("XUserEstimateRankForRating", 20), 5348: ("XLiveProtectedCreateFile", 36),
    5349: ("XLiveProtectedVerifyFile", 12), 5350: ("XLiveContentCreateAccessHandle", 28),
    5355: ("XLiveContentGetPath", 16), 5360: ("XLiveContentCreateEnumerator", 16),
    5365: ("XShowMarketplaceUI", 20), 5367: ("XContentGetMarketplaceCounts", 20),
    5372: ("XMarketplaceCreateOfferEnumerator", 24), 5376: ("XMarketplaceCreateOfferEnumeratorByOffering", 36),
    5377: ("XUserFindUsers", 28),
}
# Ordinals with our own implementation (must match the lpc_<name> functions in src/wrappers.cpp).
WRAP = {1, 2, 3, 4, 6, 7, 9, 10, 11, 12, 13, 14, 18, 20, 22, 24, 27,
        51, 55, 56, 57, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 75, 76, 78, 82, 83, 84,
        651, 1082, 1083, 5002,
        5208, 5209, 5215, 5216, 5252, 5260, 5266, 5275,
        5251, 5254, 5256,
        5262, 5263, 5264, 5265, 5267, 5270, 5276, 5277, 5289,
        5310, 5311, 5312, 5314, 5315, 5324,
        5300, 5317, 5318, 5319, 5320, 5322, 5323, 5325, 5326, 5327, 5330, 5332, 5333, 5336,
        # online extras LP2 starts once signed in to "Live": title/user storage, stats, achievements.
        # 5304/5307/5308/5344 are fatal "Unkown Function" message boxes in the dummy.
        5278, 5281, 5284, 5304, 5305, 5306, 5307, 5308, 5309, 5344, 5345, 5346}
# Names the community lists disagree on or that we could not confirm from the dummy's PDB (see notes/steam-coop.md).
UNSURE = {5376, 5377}  # 5304-5309/5344-5346 sizes checked at LP2 call sites


def pe_exports(path):
    d = open(path, "rb").read()
    e = struct.unpack_from("<I", d, 0x3C)[0]
    nsec = struct.unpack_from("<H", d, e + 6)[0]
    osz = struct.unpack_from("<H", d, e + 20)[0]
    opt = e + 24
    secs = []
    for i in range(nsec):
        o = opt + osz + 40 * i
        secs.append(struct.unpack_from("<IIII", d, o + 8))
    def off(r):
        for vs, va, rs, ro in secs:
            if va <= r < va + max(vs, rs):
                return ro + r - va
    er = struct.unpack_from("<I", d, opt + 96)[0]
    o = off(er)
    base, nfun, _, afun = struct.unpack_from("<IIII", d, o + 16)
    out = {}
    for i in range(nfun):
        r = struct.unpack_from("<I", d, off(afun) + 4 * i)[0]
        if r:
            out[base + i] = r
    return out


def pdb_publics(path):
    """Naive scan of S_PUB32 records (seg 1 = .text at RVA 0x1000 in the dummy)."""
    d = open(path, "rb").read()
    pub = collections.defaultdict(set)
    for m in re.finditer(rb"\x0e\x11", d):
        p = m.start() - 2
        ln = struct.unpack_from("<H", d, p)[0]
        if not (12 < ln < 300):
            continue
        _, offs, seg = struct.unpack_from("<IIH", d, p + 4)
        nm = d[p + 14:p + 2 + ln].split(b"\0")[0]
        if seg == 1 and nm.startswith(b"_X"):
            pub[0x1000 + offs].add(nm[1:].decode())
    return pub


def main():
    dummy = os.path.join(GAME, "xlive_dummy.dll")
    if not os.path.exists(dummy):
        dummy = os.path.join(GAME, "xlive.dll")
    exps = pe_exports(dummy)
    missing = sorted(set(exps) - set(TABLE))
    if missing:
        sys.exit("ordinals exported by the dummy but not in TABLE: %s" % missing)
    bad_wrap = sorted(WRAP - set(exps))
    if bad_wrap:
        sys.exit("WRAP ordinals the dummy doesn't export: %s" % bad_wrap)

    pdb = os.path.join(GAME, "xlive.pdb")
    report = []
    if os.path.exists(pdb):
        pub = pdb_publics(pdb)
        for o in sorted(exps):
            name, nb = TABLE[o]
            cands = pub.get(exps[o], set())
            hit = [c for c in cands if c.split("@")[0].lower() == name.lower()]
            if not hit:
                report.append("%5d %-40s NOT at dummy address (candidates: %s)" % (o, name, ", ".join(sorted(cands)) or "-"))
            else:
                db = int(hit[0].split("@")[1])
                if db != nb:
                    report.append("%5d %-40s name ok, dummy declares %d stack bytes, XDK %d%s" % (
                        o, name, db, nb, "  [WRAPPED]" if o in WRAP else ""))
    if "--check" in sys.argv:
        print("\n".join(report) if report else "all %d ordinals match the dummy's PDB" % len(exps))
    elif report:
        print("PDB cross-check: %d notes (run with --check to list them)" % len(report))

    src = os.path.join(PROJ, "src")
    with open(os.path.join(src, "xlive.def"), "w", newline="\r\n") as f:
        f.write("; generated by tools/gen_def.py -- do not edit. lpc_* = our own ordinals, fwd_* = thunks (forwards.inc).\n"
                "LIBRARY xlive\nEXPORTS\n")
        for o in sorted(exps):
            f.write("  %s=%s_%s @%d\n" % (TABLE[o][0], "lpc" if o in WRAP else "fwd", TABLE[o][0], o))
    # Kit 2026-12-04: forwarded ordinals are jump thunks, not loader forwarders (/export:x=xlive_dummy.#n), so the DLL
    # also loads in a folder without xlive_dummy.dll: the first call resolves the target (the dummy, or our built-in
    # offline layer: main.cpp FwdResolve) and caches it; the thunk jumps there with the caller's stack untouched.
    fwd = [o for o in sorted(exps) if o not in WRAP]
    with open(os.path.join(src, "forwards.inc"), "w", newline="\r\n") as f:
        f.write("// generated by tools/gen_def.py -- do not edit. Ordinals passed untouched to the dummy or the built-in layer.\n")
        f.write('extern "C" void* __cdecl FwdResolve(int ord);\n')
        f.write("static void* g_fwd[%d];\n" % len(fwd))
        for i, o in enumerate(fwd):
            f.write('extern "C" __declspec(naked) void fwd_%s() { __asm { mov eax, g_fwd[%d] } __asm { test eax, eax } '
                    '__asm { jz r } __asm { jmp eax } r: __asm { push %d } __asm { call FwdResolve } '
                    '__asm { add esp, 4 } __asm { mov g_fwd[%d], eax } __asm { jmp eax } }\n' % (TABLE[o][0], 4 * i, o, 4 * i))
    with open(os.path.join(src, "ordinals.inc"), "w", newline="\r\n") as f:
        f.write("// generated by tools/gen_def.py -- do not edit. {ordinal, name, xdk stack bytes, wrapped}\n")
        for o in sorted(exps):
            name, nb = TABLE[o]
            f.write('ORD(%d, "%s", %d, %d)\n' % (o, name, nb, 1 if o in WRAP else 0))
    print("wrote src/xlive.def, forwards.inc, ordinals.inc: %d ordinals, %d wrapped, %d forwarded" % (
        len(exps), len(WRAP), len(exps) - len(WRAP)))


if __name__ == "__main__":
    main()
