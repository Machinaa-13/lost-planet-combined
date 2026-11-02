"""Merge every game copy's files-used.csv into work\\shell\\manifest.csv and report coverage (job 08 B, Hearth).

The DLL's file-use log (work\\dll\\src\\shell\\fileuse.cpp, [Dev] FileUseLog) writes game\\<copy>\\files-used.csv. This
script merges them all, maps resource requests to the loose files they load (class -> extension from
work\\structure\\type_ids.csv), and writes:
  work\\shell\\manifest.csv   one row per used file: path, kind, first stage/scene, origin (lp2 / lpc / ours / system),
                              size, exists
  work\\shell\\required.txt   folders + a few key files the shell (LostPlanetCombined.exe) checks before starting
  work\\shell\\coverage.txt   how much of LP2's nativePC and of our lpc content the sessions touched
Usage: python build_manifest.py [--ref game\\LP2]   (reference copy for sizes/listing; default game\\LP2)
Read-only on the game folders; never touches D:\\Steam.
"""
import csv, os, sys, collections

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
HERE = os.path.dirname(os.path.abspath(__file__))
OURS = {'dinput8.dll', 'lpc.sym', 'lpc.ini', 'xlive.dll', 'lpcnet.ini', 'steam_api.dll', 'files-used.csv'}


def load_ext():
    ext = {}
    with open(os.path.join(ROOT, 'work', 'structure', 'type_ids.csv'), encoding='utf-8') as f:
        for r in csv.DictReader(f):
            if r['is_resource'] == '1' and r['extension']:
                ext[r['class']] = r['extension']
    return ext


def listing(ref):
    """{lower relative path: (relative path, size)} for everything under the reference copy's nativePC + root files."""
    out = {}
    for base, dirs, files in os.walk(ref):
        rel = os.path.relpath(base, ref)
        if rel != '.' and not rel.lower().startswith('nativepc'):
            continue  # root files only, plus nativePC (shots, crash, directx installer are not game data)
        if rel == '.':
            dirs[:] = [d for d in dirs if d.lower() == 'nativepc']
        for fn in files:
            p = fn if rel == '.' else os.path.join(rel, fn)
            try:
                out[p.lower()] = (p, os.path.getsize(os.path.join(base, fn)))
            except OSError:
                pass
    return out


def origin(p):
    pl = p.lower()
    if pl.startswith('nativepc\\lpc\\'):
        return 'lpc'
    if pl.startswith('%userprofile%') or ':' in pl:
        return 'system'
    if pl in OURS or pl.startswith('lpc') or pl == 'xlive_dummy.dll':
        return 'ours'
    return 'lp2'


def main():
    ref = os.path.join(ROOT, 'game', 'LP2')
    if '--ref' in sys.argv:
        ref = os.path.join(ROOT, sys.argv[sys.argv.index('--ref') + 1])
    ext = load_ext()
    files = listing(ref)
    rows = []
    sources = []
    gdir = os.path.join(ROOT, 'game')
    for copy in sorted(os.listdir(gdir)):
        f = os.path.join(gdir, copy, 'files-used.csv')
        if os.path.isfile(f):
            sources.append(copy)
            with open(f, encoding='utf-8', errors='replace', newline='') as fh:
                rows += [dict(r, copy=copy) for r in csv.DictReader(fh)]
    rows.sort(key=lambda r: r['first_seen'])
    used = collections.OrderedDict()  # lower path -> manifest row
    stages = collections.defaultdict(set)
    unmapped = collections.Counter()

    def use(path, kind, r, status):
        k = path.lower()
        stages[k].add(r['stage'])
        if k not in used:
            hit = files.get(k)
            used[k] = {'path': hit[0] if hit else path, 'kind': kind, 'class': r['class'], 'first_stage': r['stage'],
                       'first_scene': r['scene'], 'origin': origin(path), 'size': hit[1] if hit else '',
                       'exists': 'yes' if hit else ('no' if status == 'missing' else '?')}

    for r in rows:
        kind, p = r['kind'], r['path']
        if kind in ('file', 'write', 'probe', 'module'):
            if kind == 'probe' and r['status'] == 'missing':
                continue
            use(p, kind, r, r['status'])
        elif kind in ('res', 'redirect'):
            e = ext.get(r['class'])
            cand = 'nativePC\\' + p + '.' + e if e else None
            if cand and cand.lower() in files:
                use(cand, kind, r, 'ok')
            else:
                unmapped[r['class']] += 1  # inside an archive, or a class without a known extension
    for k, m in used.items():
        m['stages'] = ';'.join(sorted(stages[k]))

    with open(os.path.join(HERE, 'manifest.csv'), 'w', encoding='utf-8', newline='') as f:
        w = csv.DictWriter(f, ['path', 'kind', 'class', 'origin', 'size', 'exists', 'first_stage', 'first_scene', 'stages'])
        w.writeheader()
        for m in used.values():
            w.writerow({k: m[k] for k in w.fieldnames})

    # coverage
    def cov(pred):
        allf = [(k, s) for k, (p, s) in files.items() if pred(k)]
        usedf = [(k, s) for k, s in allf if k in used]
        return len(usedf), len(allf), sum(s for _, s in usedf), sum(s for _, s in allf)

    is_lpc = lambda k: k.startswith('nativepc\\lpc\\')
    is_lp2 = lambda k: k.startswith('nativepc\\') and not is_lpc(k)
    lines = ['Sessions merged: %d rows from %s' % (len(rows), ', '.join('game\\' + s for s in sources)),
             'Stages seen: ' + ', '.join(sorted({r['stage'] for r in rows})), '']
    for name, pred in (('LP2 nativePC (without lpc)', is_lp2), ('lpc (our LP1 content)', is_lpc)):
        a, b, c, d = cov(pred)
        lines.append('%-28s files %6d / %6d (%5.1f%%)   bytes %7.1f / %7.1f MB (%5.1f%%)' %
                     (name, a, b, 100.0 * a / max(b, 1), c / 2**20, d / 2**20, 100.0 * c / max(d, 1)))
    # by top folder
    lines += ['', 'LP2 nativePC by folder (used files / all files, used MB / all MB):']
    tops = collections.defaultdict(lambda: [0, 0, 0, 0])
    for k, (p, s) in files.items():
        if not is_lp2(k):
            continue
        parts = p.split('\\')
        t = parts[1] if len(parts) > 2 else '(nativePC root files)'
        tops[t][1] += 1; tops[t][3] += s
        if k in used:
            tops[t][0] += 1; tops[t][2] += s
    for t, (a, b, c, d) in sorted(tops.items(), key=lambda x: -x[1][3]):
        lines.append('  %-24s %6d / %6d   %8.1f / %8.1f MB' % (t, a, b, c / 2**20, d / 2**20))
    missing = [m['path'] for m in used.values() if m['exists'] == 'no']
    lines += ['', 'Used but missing on disk: %d' % len(missing)] + ['  ' + p for p in missing[:30]]
    lines += ['', 'Resource requests not mapped to a loose file (inside archives, or no known extension), by class:']
    lines += ['  %-28s %d' % kv for kv in unmapped.most_common(15)]
    lines += ['', 'Outside the game folder:'] + ['  %s (%s)' % (m['path'], m['kind']) for m in used.values() if m['origin'] == 'system']
    rep = '\n'.join(lines) + '\n'
    open(os.path.join(HERE, 'coverage.txt'), 'w', encoding='utf-8').write(rep)

    # required.txt for the shell: every nativePC folder (2 levels) the sessions used, plus the root program files
    need = set()
    for m in used.values():
        parts = m['path'].split('\\')
        if m['origin'] in ('lp2', 'lpc') and parts[0].lower() == 'nativepc' and len(parts) > 2:
            need.add(('lp1 ' if m['origin'] == 'lpc' else '') + 'dir ' + '\\'.join(parts[:2]))
    with open(os.path.join(HERE, 'required.txt'), 'w', encoding='utf-8') as f:
        f.write('# Written by build_manifest.py from the file-use manifest. Folders the game used in the sample sessions;\n'
                '# the shell checks they exist. "lp1 " = only needed for Lost Planet 1 content.\n')
        f.write('dir nativePC\n')
        for n in sorted(need, key=lambda s: (s.startswith('lp1'), s.lower())):
            f.write(n + '\n')
        f.write('lp1 file nativePC\\lpc\\stages.txt\n')
    print(rep)


if __name__ == '__main__':
    main()
