r"""Notes lint (Pipeline2, 2026-12-02): finds garbled text in the notes, repairs the obvious cases.

    python work\tools\noteslint.py [--fix] [--shared | --no-shared] [--fix-shared] [--json] [paths ...]

Default: every notes\**\*.md of the project and the shared side-session notes folder (mergelib.SHARED_NOTES).

What garbles our notes: Windows paths written into a Python string without r"" / escaping, e.g. "work\tools\x.py":
\t, \b, \f, \v, \a, \r, \0 become control characters (TAB, BS, FF, VT, BEL, CR, NUL) and \n a line break, so
`work\tools` reads "work	ools" and `soundN\bgm` reads "soundNgm". Also listed: mojibake (UTF-8 read as cp1252:
"â€”", "Ã©"), U+FFFD replacement characters, bytes that aren't UTF-8.

--fix repairs, in place (notes\ only; --fix-shared also the shared folder), the OBVIOUS path cases: a control
character that sits inside a path-like word (another \ or / or a drive / file extension in the same word, or inside a
`code span`, or the restored segment is a path segment used elsewhere in the notes) becomes backslash + its letter
again ("work<TAB>ools" -> "work\tools"). A line break inside an open `code span` whose next line continues a path
segment used elsewhere (`notes` + line break + `ew-ui.md`) is joined back with \n. Bytes that aren't UTF-8: a
path's octal escape (crash\20261202 read as byte 0x82 + "61202") gets its \202 back; a lone cp1252 byte (0xD7, 0x96)
becomes that character. Everything else is only listed (file:line, what, context): fix those by hand. Every changed file is first copied to <project>\notes-backups\noteslint-<time>\ and
written atomically; a file that changed on disk while being fixed is left alone (run again).
Exit code: 0 nothing left to fix by hand, 1 findings remain, 2 usage.
"""
import argparse
import datetime
import json
import os
import re
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
NOTES = os.path.join(ROOT, "notes")
BACKUPS = os.path.join(ROOT, "notes-backups")
CTRL = {"\x00": "0", "\x07": "a", "\x08": "b", "\x0b": "v", "\x0c": "f", "\t": "t", "\r": "r"}
CTRL_NAMES = {"\x00": "NUL (\\0)", "\x07": "BEL (\\a)", "\x08": "BS (\\b)", "\x0b": "VT (\\v)", "\x0c": "FF (\\f)",
              "\t": "TAB (\\t)", "\r": "CR (\\r)"}
MOJIBAKE = re.compile("â€[\u0080-\u00bf\u2018-\u203a\u20ac\u2122\u0152-\u0178\u02c6\u02dc]|Ã[\u0080-\u00bf]|Â[\u00a0-\u00bf]")
PATH_CH = r"[A-Za-z0-9_.\-)\]~$%+]"


def shared_notes():
    try:
        sys.path.insert(0, os.path.join(os.path.dirname(HERE), "merge"))
        import mergelib as ml
        return ml.SHARED_NOTES
    except Exception:  # noqa: BLE001
        return None


def files_of(paths):
    out = []
    for p in paths:
        if os.path.isfile(p):
            out.append(p)
            continue
        for dp, dns, fs in os.walk(p):
            dns[:] = [d for d in dns if not d.startswith(".")]
            for f in fs:
                if f.lower().endswith(".md"):
                    out.append(os.path.join(dp, f))
    return sorted(out)


def vocab_of(texts):
    """Path segments the notes use after a backslash (tools, notes, nativePC, flicker2 ...): evidence that a restored
    segment is a real one."""
    v = set()
    for t in texts:
        for m in re.finditer(r"\\([A-Za-z_][\w.\-]{1,40})", t):
            v.add(m.group(1).lower())
    return v


def word_at(line, i):
    """The non-space run around index i (the control char counts as part of it)."""
    a = i
    while a > 0 and not line[a - 1].isspace() or (a > 0 and line[a - 1] in CTRL and line[a - 1] != "\t"):
        a -= 1
        if a == 0:
            break
    b = i + 1
    while b < len(line) and (not line[b].isspace() or line[b] in CTRL and line[b] != "\t"):
        b += 1
    return line[a:b]


def in_code_span(line, i):
    return line[:i].count("`") % 2 == 1


def pathish(line, i, vocab):
    """Why the control char at line[i] is a lost backslash + letter (None = not sure)."""
    c = line[i]
    if i == 0 or not re.match(PATH_CH, line[i - 1]) or i + 1 >= len(line) or not re.match(r"[A-Za-z0-9_]", line[i + 1]):
        return None
    seg = CTRL[c] + re.match(r"[\w.\-]*", line[i + 1:]).group(0)
    w = word_at(line, i).replace(c, "\\" + CTRL[c])
    if re.search(r"\\.*\\|/|^[A-Za-z]:|\.[A-Za-z0-9]{1,5}\b", w) and "\\" in w:
        return "path word %s" % w.strip("`*()[],;:'\"")[:60]
    if in_code_span(line, i):
        return "in a code span"
    if seg.lower() in vocab or seg.lower().split(".")[0] in vocab:
        return "segment %s is used elsewhere" % seg
    if c != "\t":       # BS / FF / VT / BEL / NUL / lone CR never belong in a note
        return "control character between word characters"
    return None


def scan_text(text, vocab):
    """([(line_no, col, kind, detail, fixable, fix_kind)], fixed_text)."""
    finds = []
    out = []
    lines = text.split("\n")
    i = 0
    while i < len(lines):
        raw = lines[i]
        crlf = raw.endswith("\r")
        line = raw[:-1] if crlf else raw
        new = []
        for j, ch in enumerate(line):
            if ch in CTRL and not (ch == "\t" and line[:j].strip() == ""):   # a TAB indent is fine
                why = pathish(line, j, vocab)
                ctx = line[max(0, j - 30):j + 25].replace(ch, "<%s>" % CTRL_NAMES[ch].split()[0])
                finds.append({"line": i + 1, "col": j + 1, "kind": CTRL_NAMES[ch], "context": ctx,
                              "fixable": bool(why), "why": why or "not clearly a path: fix by hand"})
                new.append("\\" + CTRL[ch] if why else ch)
            elif ord(ch) < 32 and ch not in "\t":
                finds.append({"line": i + 1, "col": j + 1, "kind": "control 0x%02X" % ord(ch),
                              "context": line[max(0, j - 30):j + 25], "fixable": False, "why": "unknown control"})
                new.append(ch)
            else:
                new.append(ch)
        fixed = "".join(new)
        for m in MOJIBAKE.finditer(line):
            finds.append({"line": i + 1, "col": m.start() + 1, "kind": "mojibake", "context":
                          line[max(0, m.start() - 30):m.end() + 20], "fixable": False, "why": "UTF-8 read as cp1252"})
        if "\ufffd" in line:
            finds.append({"line": i + 1, "col": line.index("\ufffd") + 1, "kind": "U+FFFD", "context":
                          line[max(0, line.index("\ufffd") - 30):line.index("\ufffd") + 20], "fixable": False,
                          "why": "a character was lost"})
        # bytes that aren't UTF-8 (surrogate-escaped): an octal escape of a path ("crash\20261202-..." -> byte 0x82 +
        # "61202-...") gets its "\ooo" back; a lone cp1252 byte ("x" 0xD7, "-" 0x96) becomes that character in UTF-8
        if any("\udc80" <= ch <= "\udcff" for ch in fixed):
            rebuilt = []
            for k, ch in enumerate(fixed):
                if not ("\udc80" <= ch <= "\udcff"):
                    rebuilt.append(ch)
                    continue
                b = ord(ch) - 0xDC00
                ctx = fixed[max(0, k - 30):k + 20].encode("utf-8", "surrogateescape").decode("cp1252", "replace")
                prev_ok = k > 0 and re.match(PATH_CH, fixed[k - 1]) and not fixed[k - 1].isdigit()
                nxt = fixed[k + 1:k + 2]
                if prev_ok and nxt.isdigit() and "\\" in word_at(fixed, k) and 0o100 <= b <= 0o377:
                    rebuilt.append("\\%03o" % b)
                    finds.append({"line": i + 1, "col": k + 1, "kind": "octal (\\%03o)" % b, "context": ctx,
                                  "fixable": True, "why": "path with \\%03o read as an octal escape" % b})
                    continue
                try:
                    cp = bytes([b]).decode("cp1252")
                except UnicodeDecodeError:
                    cp = None
                if cp:
                    rebuilt.append(cp)
                    finds.append({"line": i + 1, "col": k + 1, "kind": "cp1252 byte 0x%02X" % b, "context": ctx,
                                  "fixable": True, "why": "a cp1252 character in a UTF-8 file: %s" % cp})
                else:
                    rebuilt.append(ch)
                    finds.append({"line": i + 1, "col": k + 1, "kind": "not UTF-8", "context": ctx,
                                  "fixable": False, "why": "byte 0x%02X isn't UTF-8 or cp1252" % b})
            fixed = "".join(rebuilt)
        # \n lost: a code span left open at the line end, the next line continues a known path segment
        if i + 1 < len(lines) and in_code_span(fixed, len(fixed)) and re.search(PATH_CH + r"$", fixed) and \
                "\\" in fixed.rsplit("`", 1)[-1] + "\\":
            nxt = lines[i + 1]
            m = re.match(r"([a-z][\w.\-]*)([\\/`]|$)", nxt)
            if m and ("n" + m.group(1)).lower() in vocab and nxt.count("`") % 2 == 1:
                finds.append({"line": i + 1, "col": len(fixed) + 1, "kind": "LF (\\n)", "context":
                              fixed[-40:] + "<LF>" + nxt[:30], "fixable": True,
                              "why": "code span split; n%s is used elsewhere" % m.group(1)})
                lines[i + 1] = fixed + "\\n" + nxt
                i += 1
                continue
        out.append(fixed + ("\r" if crlf else ""))
        i += 1
    return finds, "\n".join(out)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("paths", nargs="*")
    ap.add_argument("--fix", action="store_true", help="repair the obvious path cases in notes\\")
    ap.add_argument("--fix-shared", action="store_true", help="--fix also in the shared notes folder")
    ap.add_argument("--no-shared", action="store_true", help="don't scan the shared notes folder")
    ap.add_argument("--json", action="store_true")
    a = ap.parse_args(argv)
    roots = a.paths or [NOTES]
    sh = shared_notes()
    if not a.paths and sh and os.path.isdir(sh) and not a.no_shared:
        roots.append(sh)
    files = files_of(roots)
    datas = {}
    for f in files:
        with open(f, "rb") as fh:
            datas[f] = fh.read()
    texts = {f: b.decode("utf-8", "surrogateescape") for f, b in datas.items()}
    vocab = vocab_of(texts.values())
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    report = {"files": len(files), "findings": [], "fixed_files": [], "skipped": []}
    left = 0
    for f in files:
        finds, fixed = scan_text(texts[f], vocab)
        if not finds:
            continue
        in_notes = os.path.normcase(os.path.abspath(f)).startswith(os.path.normcase(NOTES) + os.sep)
        may_fix = (a.fix and (in_notes or a.fix_shared)) and any(x["fixable"] for x in finds)
        rel = os.path.relpath(f, ROOT) if os.path.normcase(f).startswith(os.path.normcase(ROOT)) else f
        if may_fix and fixed != texts[f]:
            st = os.stat(f)
            bdst = os.path.join(BACKUPS, "noteslint-" + stamp, os.path.basename(os.path.dirname(f)) if not in_notes
                                else "", os.path.relpath(f, NOTES) if in_notes else os.path.basename(f))
            os.makedirs(os.path.dirname(bdst), exist_ok=True)
            shutil.copy2(f, bdst)
            nb = fixed.encode("utf-8", "surrogateescape")
            with open(f, "rb") as fh:
                now = fh.read()
            if now != datas[f]:
                report["skipped"].append(rel)
                for x in finds:
                    x["fixed"] = False
            else:
                tmp = f + ".noteslint-tmp"
                with open(tmp, "wb") as fh:
                    fh.write(nb)
                shutil.copystat(f, tmp)
                if os.stat(f).st_mtime_ns != st.st_mtime_ns:
                    os.remove(tmp)
                    report["skipped"].append(rel)
                else:
                    os.replace(tmp, f)
                    report["fixed_files"].append(rel)
                    for x in finds:
                        x["fixed"] = x["fixable"]
        for x in finds:
            x["file"] = rel
            x.setdefault("fixed", False)
            report["findings"].append(x)
            if not x["fixed"]:
                left += 1
    if a.json:
        print(json.dumps(report, indent=1, ensure_ascii=False))
        return 1 if left else 0
    fixable = [x for x in report["findings"] if x["fixable"] and not x["fixed"]]
    byhand = [x for x in report["findings"] if not x["fixable"]]
    done = [x for x in report["findings"] if x["fixed"]]
    print("noteslint: %d file(s), %d finding(s): %d fixed, %d fixable with --fix, %d to fix by hand" % (
        len(files), len(report["findings"]), len(done), len(fixable), len(byhand)))
    for title, xs in (("FIXED", done), ("FIXABLE (--fix)", fixable), ("BY HAND", byhand)):
        if xs:
            print("\n%s:" % title)
            for x in xs:
                print("  %s:%d:%d %s  %s  [%s]" % (x["file"], x["line"], x["col"], x["kind"],
                                                  x["context"].encode("ascii", "backslashreplace").decode(), x["why"]))
    for s in report["skipped"]:
        print("SKIPPED (changed on disk while fixing; run again): %s" % s)
    if report["fixed_files"]:
        print("\nbackups of the %d changed file(s): %s" % (len(report["fixed_files"]),
                                                         os.path.join(BACKUPS, "noteslint-" + stamp)))
    return 1 if left else 0


if __name__ == "__main__":
    sys.exit(main())
