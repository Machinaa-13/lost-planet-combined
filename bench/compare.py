"""COMPARE: how close is the machine code of ours to the game's? A hint, never a proof: ours is made by a 2022 compiler,
the game by one from 2008, so equal code is not the goal. A low number with a PASS from CHECK is fine; a low number with
a FAIL shows where to look."""
import difflib, os, re, subprocess
import asm, check as C, tables as T


def ours(address, dll):
    """the instructions of our function; found through the symbol file, not by running it"""
    d = os.path.join(os.path.dirname(dll), "map.txt")
    if not os.path.exists(d) or os.path.getmtime(d) < os.path.getmtime(dll):
        _symbols(dll, d)
    with open(d) as f:
        for l in f:
            a, impl = l.split()
            if int(a, 16) == address:
                start = int(impl, 16)
                rows = asm.listing(dll, start, start + 0x3000)
                out = []
                far = start                      # last address a jump goes to: the function goes on at least to there
                for r in rows:
                    out.append(r)
                    m = re.match(r"j\w+ ([0-9A-F]{8})$", r[2])
                    if m and start <= int(m.group(1), 16) < start + 0x3000 and not (r[2].startswith("jmp") and int(m.group(1), 16) > r[0] + 0x1000):
                        far = max(far, int(m.group(1), 16))
                    if (r[2].startswith("ret") or r[2].startswith("jmp")) and r[0] >= far:
                        break
                return out
    raise SystemExit("0x%08x is not registered in %s" % (address, dll))


def _symbols(dll, out):
    r = subprocess.run([C.host(), "--list", dll], capture_output=True, text=True)
    with open(out, "w") as f:
        f.write(r.stdout)


def shape(text):
    """an instruction without the things two compilers choose freely: registers, label addresses, stack slots"""
    op, _, rest = text.partition(" ")
    if op.startswith("j"):
        return "jmp" if op == "jmp" else "jcc"
    rest = re.sub(r"\b(e?[abcd][xlh]|e?[sd]i|xmm\d|st\(\d\))\b", "r", rest)
    rest = re.sub(r"\[e[sb]p[^\]]*\]", "[stack]", rest)
    rest = re.sub(r"(\+)0+([0-9A-F]+h?)", r"\1\2", rest)
    op = {"movaps": "movss", "movups": "movss", "movsd": "movss"}.get(op, op)
    return op + " " + rest


def compare(address, dll=None):
    dll = dll or C.ours()
    a, b = asm.original(address, C.sizes()[address]), ours(address, dll)
    sa, sb = [shape(t) for _, _, t in a], [shape(t) for _, _, t in b]
    m = difflib.SequenceMatcher(None, sa, sb, autojunk=False)
    rough = difflib.SequenceMatcher(None, [x.split(" ")[0] for x in sa], [x.split(" ")[0] for x in sb], autojunk=False).ratio()
    side = []
    for tag, i1, i2, j1, j2 in m.get_opcodes():
        for k in range(max(i2 - i1, j2 - j1)):
            l = f"{a[i1 + k][0]:08x} {a[i1 + k][2]}" if i1 + k < i2 else ""
            r = b[j1 + k][2] if j1 + k < j2 else ""
            side.append(f"{l[:62]:62} {' ' if tag == 'equal' else '|' if l and r else '<' if l else '>'} {r[:60]}")
    return dict(similar=100 * m.ratio(), rough=100 * rough, game=len(a), ours=len(b), side=side)
