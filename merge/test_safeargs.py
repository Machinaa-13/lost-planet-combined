#!/usr/bin/env python3
"""Every script of lp1-port, gamecopy, merge, tools and scenarios must stop at --help and unknown options BEFORE it does
anything (2026-12-22: `lp1_demo_post.py --help` rewrote six files in game\\LP2, `relink.py --help` linked 19,958 files).

    python work\\merge\\test_safeargs.py [work folder]      default: the checkout this file is in

Reads the scripts, never runs one: Python by its syntax tree, PowerShell and batch files by their text. The files are
git's list (tracked, and new ones not ignored), so a new script is checked without being added anywhere; gate.py --queue
asks problems_of_branch() and refuses a branch that brings a careless script. Rules:

  .py with a __main__ block   argparse's parse_args() or safeargs.check() comes before any call that isn't plainly
                              harmless (the walk starts at the block and follows the script's own functions)
  .py that reads sys.argv or works at the top level without a __main__ block     the same, from its first line
  .py that only defines things (library modules, the scenario suite's files)     nothing to check
  parse_known_args            not accepted: it lets unknown options through
  .ps1                        [CmdletBinding()] or a [Parameter()]: then PowerShell refuses --help and unknown names; a
                              plain param() ignores them
  .bat / .cmd                 refuses arguments, or uses them

Then the helper itself (lp1-port\\safeargs.py) and gamecopy\\relink.py's name check, in a temp folder.
EXEMPT names the few scripts left out, with the reason.
"""
import argparse
import ast
import contextlib
import io
import os
import re
import subprocess
import sys
import tempfile
import warnings

HERE = os.path.dirname(os.path.abspath(__file__))
FOLDERS = ("lp1-port", "gamecopy", "merge", "tools", "scenarios")
EXEMPT = {
    "tools/rdoc_inner.py": "qrenderdoc runs its text with ARGS = {...} put in front; by hand it stops at ARGS",
    "lp1-port/lp1_demo_post.py": "refuses unknown options with a check of its own (team/room1)",
    "merge/test_train_rules.py": "takes no arguments, works in temp folders only (team/turbo3)",
    "merge/test_pull_offline.py": "makes its lab in the temp folder while it is imported (team/turbo3)",
}
GIT_READS = {"rev-parse", "ls-files", "show", "diff", "log", "status", "merge-base", "rev-list"}

# calls that change something outside the process, or could
WORK_CALLS = re.compile(
    r"(os\.(remove|unlink|rename|renames|replace|link|symlink|makedirs|mkdir|rmdir|removedirs|truncate|startfile|system|"
    r"popen|kill|chmod|utime|write|exec\w+|spawn\w+)|shutil\.(?!which|disk_usage|get_terminal_size)\w+|subprocess\.\w+|"
    r"tempfile\.(mkdtemp|mkstemp|NamedTemporaryFile|TemporaryDirectory)|urllib\..*|socket\.\w+|winreg\.(Set|Create|Delete)\w*|"
    r"frida\.\w+|zipfile\.ZipFile|exec|eval)$")
WORK_METHODS = {"write_text", "write_bytes", "unlink", "touch", "rmtree", "save", "savez", "tofile", "writestr",
                "extractall", "imwrite", "WriteProcessMemory", "TerminateProcess", "CreateProcessW", "OpenProcess"}
WRITE_MODE = re.compile(r"[wax+]")


def dotted(node):
    parts = []
    while isinstance(node, ast.Attribute):
        parts.append(node.attr)
        node = node.value
    if isinstance(node, ast.Name):
        return ".".join([node.id] + parts[::-1])
    return None


def parse(src):
    with warnings.catch_warnings():
        warnings.simplefilter("ignore")
        return ast.parse(src)


class Module:
    """A script's own functions, and its imports by the name it uses them under."""

    def __init__(self, tree):
        self.tree, self.defs, self.imports = tree, {}, {}
        for n in tree.body:
            if isinstance(n, (ast.FunctionDef, ast.ClassDef)):
                self.defs[n.name] = n
            if isinstance(n, ast.ClassDef):
                for m in n.body:
                    if isinstance(m, ast.FunctionDef):
                        self.defs.setdefault("." + m.name, m)
        for n in ast.walk(tree):
            if isinstance(n, ast.Import):
                for a in n.names:
                    self.imports[a.asname or a.name.split(".")[0]] = a.name if a.asname else a.name.split(".")[0]
            elif isinstance(n, ast.ImportFrom) and n.module:
                self.imports.update({a.asname or a.name: "%s.%s" % (n.module, a.name) for a in n.names})


class Walk:
    """Source order from the first line: does the script work before its arguments are checked? Follows its own
    functions, and those of the other modules in the folders (mods: {module name: Module})."""

    def __init__(self, mod, mods):
        self.mod, self.mods = mod, mods
        self.work, self.checked, self.known = [], False, False
        self.entered, self.line = set(), None

    def enter(self, mod, fn):
        if isinstance(fn, ast.ClassDef):
            fn = next((m for m in fn.body if isinstance(m, ast.FunctionDef) and m.name == "__init__"), None)
        if fn is None or id(fn) in self.entered:
            return
        self.entered.add(id(fn))
        was, self.mod = self.mod, mod
        self.run(fn.body)
        self.mod = was

    def only_reads(self, cmd):
        """["git", .., "rev-parse", ..], or this script again under another Python with the same arguments."""
        words = [n.value for n in cmd.elts if isinstance(n, ast.Constant)] if isinstance(cmd, ast.List) else []
        return (words[:1] == ["git"] and bool(GIT_READS & set(words))) or (
            re.sub(r"\s", "", ast.unparse(cmd)).endswith("os.path.abspath(__file__)]+sys.argv[1:]"))

    def call(self, node):
        f = node.func
        name = dotted(f) or ""
        attr = f.attr if isinstance(f, ast.Attribute) else name
        head, _, rest = name.partition(".")
        if head in self.mod.imports and not (rest == "" and head in self.mod.defs):
            name = self.mod.imports[head] + ("." + rest if rest else "")
        if attr == "parse_known_args":
            self.known = True
        if attr == "parse_args" or name == "safeargs.check":
            self.checked = True
        elif name in ("open", "io.open", "os.fdopen"):
            mode = node.args[1] if len(node.args) > 1 else next((k.value for k in node.keywords if k.arg == "mode"), None)
            if mode is not None and not (isinstance(mode, ast.Constant) and not WRITE_MODE.search(str(mode.value))):
                self.work.append((self.line, "open(.., %s)" % ast.unparse(mode)))
        elif name == "subprocess.run" and node.args and self.only_reads(node.args[0]):
            pass
        elif WORK_CALLS.match(name) or attr in WORK_METHODS:
            self.work.append((self.line, name or "." + attr))
        elif isinstance(f, ast.Name) and f.id in self.mod.defs:
            self.enter(self.mod, self.mod.defs[f.id])
        elif name.count(".") == 1 and name.split(".")[0] in self.mods:
            m = self.mods[name.split(".")[0]]
            self.enter(m, m.defs.get(name.split(".")[1]))
        elif isinstance(f, ast.Attribute) and "." + attr in self.mod.defs and head not in self.mod.imports:
            self.enter(self.mod, self.mod.defs["." + attr])

    def run(self, node, top=False):
        if self.checked or self.work or node is None:
            return
        if isinstance(node, list):
            for n in node:
                if top:
                    self.line = n.lineno
                self.run(n)
        elif isinstance(node, ast.If):
            self.run(node.test)
            if self.checked:
                return
            fine = []
            for branch in (node.body, node.orelse):     # each on its own: a check in one says nothing about the other
                self.checked = False
                self.run(branch)
                last = branch[-1] if branch else None
                leaves = isinstance(last, (ast.Return, ast.Raise)) or (
                    isinstance(last, ast.Expr) and isinstance(last.value, ast.Call) and dotted(last.value.func) == "sys.exit")
                fine.append(self.checked or leaves)
                if self.work:
                    return
            self.checked = all(fine)
        elif isinstance(node, ast.Call):
            if isinstance(node.func, ast.Attribute):
                self.run(node.func.value)
            self.run(list(node.args) + [k.value for k in node.keywords])
            if not self.checked:
                self.call(node)
        elif not isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef, ast.Lambda)):
            self.run(list(ast.iter_child_nodes(node)))


def is_main(n):
    return isinstance(n, ast.If) and "__name__" in ast.unparse(n.test) and "__main__" in ast.unparse(n.test)


def check_py(src, mods=None):
    """None when fine, else what's wrong."""
    mod = Module(parse(src))
    body = mod.tree.body
    guard = [n for n in body if is_main(n)]
    w = Walk(mod, mods or {})
    w.run([n for n in body if not is_main(n)], top=True)
    argv = any(dotted(n) == "sys.argv" for b in body if not isinstance(b, (ast.FunctionDef, ast.ClassDef))
               for n in ast.walk(b) if isinstance(n, ast.Attribute))
    if not guard and not w.work and not argv:
        return None       # only defines things
    w.run([n for g in guard for n in g.body], top=True)
    if w.work:
        return "line %s: %s before --help / unknown options are looked at" % w.work[0]
    if w.known:
        return "parse_known_args() lets unknown options through"
    return None if w.checked else "no look at --help / unknown options: safeargs.check(__doc__) first, or argparse"


def check_ps1(src):
    src = re.sub(r"<#.*?#>", "", src, flags=re.S)
    code = "\n".join(l for l in src.splitlines() if not l.lstrip().startswith("#"))
    m = re.match(r"\s*(\[CmdletBinding\((.*?)\)\]\s*)?param\s*\(", code, re.I | re.S)
    if not m:
        return "no param() block at the top: every argument is ignored"
    block = code[m.end():].split("\n)")[0].split("\n$")[0]
    if m.group(1) or re.search(r"\[Parameter\b", block, re.I):
        return None           # PowerShell itself refuses "--help" and unknown -names
    return "a plain param() ignores unknown arguments: put [CmdletBinding()] in front of it"


def check_bat(src):
    return None if re.search(r"%~?[1*]", src) else "arguments are ignored: refuse them (if not \"%~1\"==\"\" ...)"


CHECKS = {".py": check_py, ".ps1": check_ps1, ".bat": check_bat, ".cmd": check_bat}


def scripts(work):
    out = subprocess.run(["git", "-C", work, "ls-files", "--cached", "--others", "--exclude-standard", "--", *FOLDERS],
                         capture_output=True, text=True, check=True).stdout
    return sorted({f for f in out.splitlines() if os.path.splitext(f)[1].lower() in CHECKS and
                   os.path.isfile(os.path.join(work, f))})


def problems(work, changed=None):
    """{script: what's wrong}. changed: {script: text} to check instead of the folder's own (it lends the modules)."""
    src = {}
    for f in scripts(work):
        with open(os.path.join(work, f), encoding="utf-8-sig", errors="replace") as fh:
            src[f] = fh.read()
    src.update(changed or {})
    mods = {os.path.basename(f)[:-3]: Module(parse(src[f])) for f in src if f.endswith(".py")}
    bad = {}
    for f in sorted(src if changed is None else changed):
        ext = os.path.splitext(f)[1].lower()
        why = None if f in EXEMPT else check_py(src[f], mods) if ext == ".py" else CHECKS[ext](src[f])
        if why:
            bad[f] = why
    return bad


def problems_of_branch(work, branch, main="main"):
    """problems() of the scripts a branch adds or changes, as they are once merged (gate.py --queue asks). {} when the
    merge conflicts: the train says so itself."""
    def git(*a):
        return subprocess.run(["git", "-C", work] + list(a), capture_output=True, text=True, encoding="utf-8",
                              errors="replace")
    m = git("merge-tree", "--write-tree", main, branch)
    if m.returncode:
        return {}
    tree = m.stdout.split()[0]
    names = git("diff", "--name-only", "--diff-filter=AMR", main, tree, "--", *FOLDERS).stdout.splitlines()
    new = {f: git("show", tree + ":" + f).stdout.lstrip("\ufeff") for f in names if os.path.splitext(f)[1].lower() in CHECKS}
    return problems(work, new) if new else {}


def exits(fn, *a, **k):
    """(exit code or None, what it printed)"""
    out = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
        try:
            fn(*a, **k)
            code = None
        except SystemExit as e:
            code = e.code or 0
    return code, out.getvalue()


def test_rules():
    """The checker sees what it must see (made-up scripts, as text)."""
    head = "import argparse, os, shutil, sys, safeargs\ndef work():\n    os.makedirs(sys.argv[1])\n"
    main_ = "if __name__ == '__main__':\n"
    bad = [head + main_ + "    work()\n",
           head + main_ + "    print(sys.argv)\n",
           head + "work()\n",
           head + "for a in sys.argv[1:]:\n    print(a)\n",
           head + main_ + "    work()\n    safeargs.check(__doc__)\n",
           head + "shutil.rmtree('x')\n" + main_ + "    safeargs.check(__doc__)\n",
           head + main_ + "    if sys.argv[1] == 'x':\n        safeargs.check(__doc__)\n    work()\n",
           head + main_ + "    if sys.argv[1] == 'x':\n        work()\n        sys.exit()\n    safeargs.check(__doc__)\n",
           head + main_ + "    a, rest = argparse.ArgumentParser().parse_known_args()\n    work()\n",
           head + main_ + "    open(sys.argv[1], 'w')\n    argparse.ArgumentParser().parse_args()\n"]
    good = [head, head + main_ + "    safeargs.check(__doc__)\n    work()\n",
            head + "def main():\n    ap = argparse.ArgumentParser()\n    a = ap.parse_args()\n    work()\n" + main_ + "    main()\n",
            head + main_ + "    if not sys.argv[1:]:\n        print(__doc__)\n        sys.exit(2)\n    safeargs.check(__doc__)\n    work()\n",
            head + "safeargs.check(__doc__)\nwork()\n"]
    for src in bad:
        assert check_py(src), src
    for src in good:
        assert check_py(src) is None, (check_py(src), src)
    lib = {"lib": Module(parse("import os\ndef go():\n    os.remove('x')\n"))}
    assert check_py("import lib\nlib.go()\n", lib)
    assert check_ps1("param([string]$Until = '')\n") and check_ps1("Remove-Item x\n")
    assert check_ps1("# [CmdletBinding()]\nparam([string]$Until = '')\n$x = 1\n")
    assert check_ps1("# x\n[CmdletBinding()]\nparam([string]$Until = '')\n") is None
    assert check_ps1("param([Parameter(Mandatory)][ValidatePattern('^LP2[b-z]$')][string]$Name)\n") is None
    assert check_bat("@echo off\ncl x.cpp\n") and check_bat('if not "%~1"=="" exit /b 2\n') is None


def test_helper(work):
    sys.path.insert(0, os.path.join(work, "lp1-port"))
    import safeargs
    with tempfile.TemporaryDirectory() as d:
        p = os.path.join(d, "tool.py")
        with open(p, "w") as f:
            f.write('import sys\na = sys.argv\nif "--dry" in a or a[1] == "-n": pass\nx = a[a.index("--out") + 1]\n'
                    'run(["git", "--other"])\n')

        def chk(*argv, **k):
            return exits(safeargs.check, "what it does", argv=list(argv), source=p, **k)
        for argv in ((), ("s104",), ("--dry",), ("s1", "--out", "LP2q", "-n"), ("-90.0", "-"), ("--", "--x")):
            assert chk(*argv)[0] is None, argv
        for argv in (("--help",), ("-h",), ("/?",), ("s1", "--out", "x", "--help")):
            assert chk(*argv) == (0, "what it does\n"), argv
        for argv in (("--dri",), ("s1", "--other"), ("--out=x",), ("-x",)):
            code, said = chk(*argv)
            assert code == 2 and "Nothing done" in said and "--dry --out -n" in said, (argv, said)
        assert chk("--level", options="--level")[0] is None and chk("--dry", options="--level")[0] == 2


def test_relink(work):
    sys.path.insert(0, os.path.join(work, "gamecopy"))
    import relink
    with tempfile.TemporaryDirectory() as games:
        for f in ("LP2/LP2DX11.exe", "LP2/nativePC/lpc/s1/a.sbc", "LP2b/LP2DX11.exe", "LP2c/readme.txt", "LP1b/x.exe"):
            os.makedirs(os.path.dirname(os.path.join(games, f)), exist_ok=True)
            open(os.path.join(games, f), "w").close()
        was = sorted(os.listdir(games))
        for argv in (["--help"], ["-h"], ["--dyr", "LP2b"], ["LP2"], ["LP2c"], ["LP2d"], ["LP1b"], ["help"], ["../x"],
                     ["LP2b/../LP2e"], [os.path.join(games, "LP2b")], ["--dry", "--help"]):
            code, said = exits(relink.main, argv, games)
            assert code == (0 if {"--help", "-h"} & set(argv) else 2), (argv, code, said)
        assert exits(relink.main, [], games)[0] is None and exits(relink.main, ["LP2b", "LP2b"], games)[0] is None
        assert sorted(os.listdir(games)) == was and not os.path.exists(os.path.join(games, "LP2b", "nativePC"))
        assert "0 stale, 1 new (dry)" in exits(relink.main, ["LP2b", "--dry"], games)[1]
        assert not os.path.exists(os.path.join(games, "LP2b", "nativePC"))
        assert "0 stale, 1 new" in exits(relink.main, ["LP2b"], games)[1]
        assert os.path.samefile(os.path.join(games, "LP2", "nativePC", "lpc", "s1", "a.sbc"),
                                os.path.join(games, "LP2b", "nativePC", "lpc", "s1", "a.sbc"))


def test_branch_check():
    """problems_of_branch on a throw-away repo: a new careless script is found, a careful one isn't."""
    with tempfile.TemporaryDirectory() as d:
        def git(*a):
            subprocess.run(["git", "-C", d, "-c", "user.name=t", "-c", "user.email=t@t", "-c", "core.autocrlf=false"] +
                           list(a), check=True, capture_output=True)

        def put(name, text):
            os.makedirs(os.path.join(d, "tools"), exist_ok=True)
            with open(os.path.join(d, "tools", name), "w") as f:
                f.write(text)
            git("add", "-A")
            git("commit", "-m", name)
        git("init", "-b", "main")
        put("old.py", "import os\nos.remove('x')\n")
        git("checkout", "-b", "team/x")
        put("good.py", "import argparse, os\nargparse.ArgumentParser().parse_args()\nos.remove('x')\n")
        assert problems_of_branch(d, "team/x") == {}
        put("bad.py", "import os\nos.remove('x')\n")
        git("checkout", "main")
        assert list(problems_of_branch(d, "team/x")) == ["tools/bad.py"]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("work", nargs="?", default=os.path.dirname(HERE))
    a = ap.parse_args()
    test_rules()
    test_helper(a.work)
    test_relink(a.work)
    test_branch_check()
    files = scripts(a.work)
    bad = problems(a.work)
    for f in files:
        if f in EXEMPT:
            print("exempt   %s: %s" % (f, EXEMPT[f]))
    for f, why in bad.items():
        print("FAIL     %s: %s" % (f, why))
    print("%d scripts: %s" % (len(files), "%d would work before looking at --help" % len(bad) if bad else "ok"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
