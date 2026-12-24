"""Set, clear or show the Large Address Aware flag (IMAGE_FILE_LARGE_ADDRESS_AWARE, 0x20) on a 32-bit exe.
With it, a 32-bit process gets 4 GB of address space on 64-bit Windows instead of 2 GB.
Only the PE header's Characteristics word changes, plus the optional-header checksum; the timestamp and SizeOfImage
(which our DLL's version check uses) stay the same.

Usage: python laa.py <exe> [on|off|show]
"""
import os
import struct
import sys

LAA = 0x0020


def pe_checksum(data, csum_off):
    total = 0
    n = len(data) // 2 * 2
    for i in range(0, n, 2):
        if csum_off <= i < csum_off + 4:
            continue
        total += data[i] | (data[i + 1] << 8)
        total = (total & 0xFFFF) + (total >> 16)
    if len(data) % 2:
        total += data[-1]
        total = (total & 0xFFFF) + (total >> 16)
    total = (total & 0xFFFF) + (total >> 16)
    return (total + len(data)) & 0xFFFFFFFF


def main():
    path, mode = sys.argv[1], (sys.argv[2] if len(sys.argv) > 2 else "show")
    data = bytearray(open(path, "rb").read())
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    ch_off = pe + 22
    csum_off = pe + 24 + 64
    ch = struct.unpack_from("<H", data, ch_off)[0]
    if mode == "show":
        print("%s: %s (characteristics 0x%04x)" % (path, "LAA on" if ch & LAA else "LAA off", ch))
        return
    want = (ch | LAA) if mode == "on" else (ch & ~LAA)
    if want == ch:
        print("%s: already %s" % (path, mode))
        return
    struct.pack_into("<H", data, ch_off, want)
    struct.pack_into("<I", data, csum_off, pe_checksum(data, csum_off))
    # a new file, swapped in: game\\LP2's LP2DX11.exe is one file with every test copy's (hard links; Turbo3 2026-12-24)
    with open(path + ".new", "wb") as f:
        f.write(data)
    os.replace(path + ".new", path)
    print("%s: LAA %s (characteristics 0x%04x -> 0x%04x)" % (path, mode, ch, want))


if __name__ == "__main__":
    main()
