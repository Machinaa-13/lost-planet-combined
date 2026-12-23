r"""Hang sweep (2026-11-25): guard every __try whose block calls LP2 code (resource / sound / unit calls, vtable slots,
function-pointer casts, hook originals) with Lp2LockSnap + Lp2LockFault (src\lp2_locks.h), so a fault inside LP2 gives
back the locks it held instead of freezing the game. Idempotent (only plain EXCEPTION_EXECUTE_HANDLER blocks change).
  python work\tools\lock_sweep.py [--dry] <file.cpp> ...      (host-side files only: not feel\ game\ rebuild\ module\)
Notes: notes\engine\sound.md "Leaked sound locks"."""
import re, sys, os
PAT = re.compile(r"GetResource|kGetResource|0x0049FE10|\bRelease\s*\(|kRelease|mtRelease|0x0049E4A0|0x0049D2F0|SePlay|SeStop|"
                 r"StreamRequest|StreamStop|kStreamRequest|oStreamRequest|SetModel|Spawn|PlaySched|SpawnFx|Kill_t|\(\*\(void\*\*\*\)|"
                 r"Slot\(|0x00577|0x0057D|0x00832F00|vftable|\(\*\*\(void|\(\(\w+_t\)|(?<![A-Za-z0-9_])o[A-Z]\w*\s*\(")


def sweep(path, dry):
    s = open(path, "rb").read().decode("utf-8")
    nl = "\r\n" if "\r\n" in s else "\n"
    base = os.path.basename(path)
    n, skipped, edits = 0, [], []
    for m in re.finditer(r"__try\b", s):
        j = m.end()
        while s[j] in " \t\r\n":
            j += 1
        if s[j] != "{":
            continue
        depth, k = 0, j
        while True:
            c = s[k]
            if c == "{":
                depth += 1
            elif c == "}":
                depth -= 1
                if depth == 0:
                    break
            k += 1
        body = s[j:k + 1]
        em = re.match(r"\s*__except\s*\(\s*EXCEPTION_EXECUTE_HANDLER\s*\)", s[k + 1:k + 200])
        if not em or not PAT.search(body):
            continue
        line = s.count("\n", 0, m.start()) + 1
        ls = s.rfind("\n", 0, m.start()) + 1
        before = s[ls:m.start()]
        name = "lp2snap%d" % line
        prev = s[:m.start()].rstrip()
        if before.strip() == "":
            ins = (ls, before + "Lp2LockSnap %s;   // Hang 2026-11-25: give back LP2 locks a fault leaves held%s" % (name, nl))
        elif prev and prev[-1] in "{;}":
            ins = (m.start(), "Lp2LockSnap %s; " % name)
        else:
            skipped.append(line)
            continue
        g = em.group(0)
        es = k + 1 + (len(g) - len(g.lstrip()))
        ee = k + 1 + em.end(0)
        edits.append(ins)
        edits.append((es, ee, '__except (Lp2LockFault(GetExceptionCode(), %s, "%s:%d"))' % (name, base, line)))
        n += 1
    if not n:
        print(path, "0 guarded skipped", skipped)
        return
    for e in sorted(edits, key=lambda e: e[0], reverse=True):
        s = s[:e[0]] + e[1] + s[e[0]:] if len(e) == 2 else s[:e[0]] + e[2] + s[e[1]:]
    if '"../lp2_locks.h"' not in s and '"lp2_locks.h"' not in s:
        inc = "lp2_locks.h" if os.path.basename(os.path.dirname(os.path.abspath(path))) == "src" else "../lp2_locks.h"
        incs = list(re.finditer(r'^#include "[^"]+"[^\n]*\n', s, re.M))
        at = incs[-1].end() if incs else 0
        s = s[:at] + '#include "%s"   // Hang 2026-11-25: Lp2LockSnap / Lp2LockFault%s' % (inc, nl) + s[at:]
    if not dry:
        open(path, "wb").write(s.encode("utf-8"))
    print(path, n, "guarded skipped", skipped)


sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "lp1-port"))
import safeargs  # noqa: E402
safeargs.check(__doc__)
dry = "--dry" in sys.argv
for p in [a for a in sys.argv[1:] if a != "--dry"]:
    sweep(p, dry)
