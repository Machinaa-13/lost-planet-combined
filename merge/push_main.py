"""Push main to the private GitHub backup, but only after a safety scan (lead, 2026-12-04).

Chris's rule (2026-12-04): push `main` automatically after a train passed and was installed, if the scan below is
clean. Anything flagged -> nothing is pushed, ask Chris first. Never pushes other branches or tags, never forces.

    python work\\merge\\push_main.py            scan origin/main..main, push if clean
    python work\\merge\\push_main.py --dry-run  scan only

The scan covers every blob that is new in main since origin/main:
  - file types that are game content or binaries (.arc .tex .mod .sbc .exe .dll .pdb .dds .wav .xwb .map ...)
  - any file over 20 MB
  - decompiler output (FUN_/DAT_ in function bodies, `undefinedN` in .c/.cpp/.h outside our known tooling)
  - secrets (key = long token, GitHub tokens, private keys)
  - Halo / Bungie content names
Exit codes: 0 pushed (or nothing new / dry run clean), 1 git error, 2 flagged (nothing pushed).
"""
import argparse
import os
import re
import subprocess
import sys

WORK = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MAX_BYTES = 20 * 1024 * 1024
BAD_EXT = {".arc", ".tex", ".mod", ".sbc", ".exe", ".dll", ".pdb", ".dds", ".wav", ".ogg", ".xwb", ".xsb", ".xgs",
           ".sngw", ".sdl", ".lmt", ".efl", ".gpr", ".rep", ".map", ".bik", ".wmv", ".pak", ".dmp", ".npz", ".npy",
           ".bin", ".rec", ".png", ".jpg", ".zip", ".7z"}
# Our own Ghidra tooling and struct plans use `undefinedN` as type names; these are not decompiled code.
UNDEF_OK = re.compile(r"^(ghidra-scripts|ghidra-sync|py|structure|dll/tools|packs)/|\.md$|\.tsv$|\.java$|\.py$")
CODE_EXT = (".c", ".cpp", ".h", ".inc")
RX = {
    "decompiled code": re.compile(rb"\b(?:undefined[1248]|FUN_00[0-9a-f]{6}\s*\([^)]*\)\s*\{)"),
    "secret": re.compile(rb"(?i)(?:api[_-]?key|secret|password|passwd|(?<!publickey)token)\s*[=:]\s*[\"']?[A-Za-z0-9_\-/+]{16,}"),
    "GitHub token": re.compile(rb"gh[pousr]_[A-Za-z0-9]{30,}"),
    "private key": re.compile(rb"-----BEGIN [A-Z ]*PRIVATE KEY-----"),
    "Halo content": re.compile(rb"(?i)\bbungie\b|salvation\.map|\.map\b[^\n]{0,40}halo|halo[^\n]{0,40}\.map\b"),
}


def git(*a, inp=None):
    return subprocess.run(["git", "-C", WORK, *a], input=inp, capture_output=True, check=False)


def new_blobs(base, tip):
    r = git("rev-list", "--objects", tip, "--not", base) if base else git("rev-list", "--objects", tip)
    if r.returncode:
        sys.exit(f"git rev-list failed: {r.stderr.decode(errors='replace')}")
    out = []
    for line in r.stdout.decode(errors="replace").splitlines():
        h, _, path = line.partition(" ")
        if path:
            out.append((h, path))
    return out


def scan(blobs):
    flags = []
    if not blobs:
        return flags
    p = subprocess.Popen(["git", "-C", WORK, "cat-file", "--batch"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    for h, path in blobs:
        p.stdin.write(h.encode() + b"\n")
        p.stdin.flush()
        hdr = p.stdout.readline().split()
        if len(hdr) < 3:
            continue
        kind, size = hdr[1], int(hdr[2])
        data = p.stdout.read(size)
        p.stdout.read(1)
        if kind != b"blob":
            continue
        ext = os.path.splitext(path)[1].lower()
        if path == "merge/push_main.py":
            continue  # this file names the patterns it looks for
        if path.startswith("lp1-port/crumble_data/") and ext == ".npz":
            pass  # known, already on GitHub (Chris knows; strip before inviting others)
        elif ext in BAD_EXT:
            flags.append((path, f"file type {ext}"))
        if size > MAX_BYTES:
            flags.append((path, f"{size / 1048576:.1f} MB (limit 20 MB)"))
        for name, rx in RX.items():
            if name == "decompiled code" and (not path.lower().endswith(CODE_EXT) or UNDEF_OK.search(path)):
                continue
            m = rx.search(data)
            if m:
                flags.append((path, f"{name}: {m.group(0)[:50]!r}"))
    p.stdin.close()
    p.wait()
    return flags


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dry-run", action="store_true")
    a = ap.parse_args()
    if git("fetch", "origin", "main").returncode:
        print("warning: fetch failed; scanning against the last known origin/main")
    base = git("rev-parse", "--verify", "-q", "origin/main").stdout.decode().strip()
    tip = git("rev-parse", "main").stdout.decode().strip()
    if base and git("merge-base", "--is-ancestor", base, tip).returncode:
        print(f"STOP: origin/main {base[:7]} is not an ancestor of main {tip[:7]} (history differs). Ask Chris.")
        return 2
    if base == tip:
        print(f"nothing new: origin/main = main = {tip[:7]}")
        return 0
    blobs = new_blobs(base, tip)
    n = int(git("rev-list", "--count", tip, "--not", base).stdout or 0) if base else -1
    flags = scan(blobs)
    print(f"scanned {len(blobs)} new file version(s) in {n} commit(s) {base[:7]}..{tip[:7]}")
    if flags:
        print(f"FLAGGED ({len(flags)}): nothing pushed. Ask Chris before pushing.")
        for path, why in flags[:60]:
            print(f"  {path}: {why}")
        return 2
    if a.dry_run:
        print("clean (dry run, not pushed)")
        return 0
    r = git("push", "origin", "main:main")
    sys.stdout.write(r.stdout.decode(errors="replace") + r.stderr.decode(errors="replace"))
    if r.returncode:
        print("push FAILED")
        return 1
    print(f"pushed main {tip[:7]} to origin")
    return 0


if __name__ == "__main__":
    sys.exit(main())
