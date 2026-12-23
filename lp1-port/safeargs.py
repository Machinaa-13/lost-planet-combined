"""One line for scripts that read sys.argv themselves: --help and unknown options stop them before they do anything.

    if __name__ == "__main__":
        safeargs.check(__doc__)          # first statement
        main()

2026-12-22: `lp1_demo_post.py --help` rewrote six files in game\\LP2 and `relink.py --help` made a folder game\\--help
with 19,958 hard links, because a hand-written argument loop ignores what it doesn't know or takes it for a name.

check(doc)  -h / --help / -? / /?   prints the script's docstring and exits 0
            an option the script doesn't read    says so, lists the ones it reads, exits 2
            anything else        returns, sys.argv untouched
The options a script reads are taken from its own source: string constants like "--dry" that it compares, looks up or
indexes ("--dry" in argv, argv.index("--out"), opt["--yaw"], opt.get("--copy")). So a new option needs no second list.
Give options="--a --b" where that can't work (audio_compare.py strips the dashes first). Negative numbers are values, a
lone "-" too; everything after "--" is left alone. New scripts: argparse does all this by itself.
merge\\test_safeargs.py checks every script of lp1-port, gamecopy, merge, tools and scenarios.

copy_name(name, games)  a game copy's name, or exit 2: an existing game\\LP2<letter> with its exe, never a path.
Python 3 stdlib only; importing it does nothing. Other folders: sys.path.append(<work>\\lp1-port) first.
"""
import ast
import os
import re
import sys

HELP = ("-h", "--help", "-?", "/?")
_OPTION = re.compile(r"--?[A-Za-z][\w-]*$")


def is_option(a):
    """"--x", "-x", "--x=1": yes; "-30.0", "-", "s104": no."""
    if len(a) < 2 or a[0] != "-":
        return False
    try:
        float(a)
        return False
    except ValueError:
        return True


def options_of(source):
    """The option strings a script's source reads (see above)."""
    found = set()

    def add(node):
        for n in ast.walk(node):
            if isinstance(n, ast.Constant) and isinstance(n.value, str) and _OPTION.match(n.value):
                found.add(n.value)
    for n in ast.walk(ast.parse(source)):
        if isinstance(n, ast.Compare):
            add(n)
        elif isinstance(n, ast.Call) and isinstance(n.func, ast.Attribute) and n.func.attr in ("index", "get", "pop"):
            for a in n.args[:1]:
                add(a)
        elif isinstance(n, ast.Subscript) and isinstance(n.slice, ast.Constant):
            add(n.slice)
    return found - set(HELP)


def check(doc, options=None, argv=None, source=None):
    """Exits on help / an unknown option, else returns. argv: the arguments (default sys.argv[1:]); source: the script's
    file (default: the caller's)."""
    argv = list(sys.argv[1:] if argv is None else argv)
    source = source or sys._getframe(1).f_code.co_filename
    if "--" in argv:
        argv = argv[:argv.index("--")]
    name = os.path.basename(source)
    if any(a in HELP for a in argv):
        print((doc or "%s: no description; read its first lines" % name).strip())
        sys.exit(0)
    asked = [a for a in argv if is_option(a)]
    if not asked:
        return
    if options is not None:
        known = set(options.split())
    else:
        with open(source, encoding="utf-8-sig") as f:
            known = options_of(f.read())
    bad = [a for a in asked if a not in known]
    if bad:
        print("%s: unknown option %s (it reads: %s; --help tells more). Nothing done." % (
            name, " ".join(bad), " ".join(sorted(known)) or "none"), file=sys.stderr)
        sys.exit(2)


def after_dashes():
    """A Blender script's own arguments: blender --python x.py -- <these>. Without "--" all of them."""
    a = sys.argv[1:]
    return a[a.index("--") + 1:] if "--" in a else a


def copy_name(name, games):
    """name when games\\<name> is an existing LP2 game copy (LP2b..LP2z), else exits 2 before anything is written."""
    exe = os.path.join(games, name, "LP2DX11.exe")
    if not re.match(r"LP2[b-z]\Z", name) or not os.path.isfile(exe):
        print("%r is not an existing game copy (LP2b..LP2z in %s). Nothing done." % (name, games), file=sys.stderr)
        sys.exit(2)
    return name
