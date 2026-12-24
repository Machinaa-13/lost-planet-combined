r"""Add function / label names to the function map, the names list and the rebuild tracker in one step.

Usage (from work\):
    python py\add_names.py <names.csv> [--dry]
    python py\add_names.py --from-structure [--dry]   # core_api.tsv + singletons.csv + createProperty getters/setters

<names.csv> has the columns of function-map\names_to_apply.csv: address,kind,namespace,name,confidence,evidence
(kind = function or label). See function-map\NAMES.md for the rules.

What it does per row:
  function: looks the address up in function-map\function_map.csv (must be a function start).
    - default name (FUN_..., source DEFAULT)      -> replaced by namespace::name
    - structural MT name (vfunc_NN, shared_xxxx) -> becomes vfunc_NN_<name> (slot kept, namespace kept)
    - a name marked "does" in names_to_apply.csv (only what the code does) -> replaced by a purpose name
    - anything else (ctor, getDTI, an earlier semantic name) -> left alone and reported
    then appends the row to names_to_apply.csv and updates the tracker's name column if it was default/structural.
  label: appended to names_to_apply.csv unless the same address already has that name.
Files are rewritten atomically (temp file + replace); CSV layout and CRLF line ends are kept.
"""
import csv, os, re, sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))  # work\
FMAP = os.path.join(HERE, 'function-map', 'function_map.csv')
NAMES = os.path.join(HERE, 'function-map', 'names_to_apply.csv')
TRACK = os.path.join(HERE, 'rebuild', 'tracker.csv')
STRUCT = os.path.join(HERE, 'structure')
STRUCTURAL = re.compile(r'^(vfunc_\d+|shared_[0-9a-f]+)$')
DEFAULT = re.compile(r'^(thunk_)?FUN_[0-9a-f]+$')


def read(path):
    with open(path, newline='', encoding='latin-1') as f:
        r = csv.DictReader(f)
        return r.fieldnames, list(r)


def write(path, fields, rows):
    tmp = path + '.tmp'
    with open(tmp, 'w', newline='', encoding='latin-1') as f:
        w = csv.DictWriter(f, fieldnames=fields, lineterminator='\r\n')
        w.writeheader()
        w.writerows(rows)
    os.replace(tmp, path)


def norm(a):
    return '0x%08x' % int(a, 16)


def from_structure():
    out = []
    with open(os.path.join(STRUCT, 'core_api.tsv'), encoding='latin-1') as f:
        for line in f:
            if line.startswith('#') or not line.strip():
                continue
            p = line.rstrip('\n').split('\t')
            kind = {'F': 'function', 'D': 'label', 'L': 'label'}.get(p[0])
            if kind:
                name = p[3] if p[0] != 'L' else p[3]
                out.append(dict(address=norm(p[1]), kind=kind, namespace=p[2], name=name, confidence='high',
                                evidence='core_api.tsv: ' + p[5][:80]))
    _, s = read(os.path.join(STRUCT, 'singletons.csv'))
    for r in s:
        out.append(dict(address=norm(r['global']), kind='label', namespace='', name=r['name'],
                        confidence=r['confidence'] if r['confidence'] in ('high', 'medium') else 'medium',
                        evidence='singletons.csv (%s)' % r['evidence']))
    # createProperty getters/setters: only addresses used by exactly one (class, field, role)
    _, cf = read(os.path.join(STRUCT, 'class_fields.csv'))
    use = {}
    for r in cf:
        for role, col in (('get', 'getter'), ('set', 'setter')):
            a = r.get(col, '').strip()
            if a.startswith('0x') and 0x401000 <= int(a, 16) < 0x012fc000:
                use.setdefault(norm(a), set()).add((r['class'], r['name'], role))
    for a, u in sorted(use.items()):
        if len(u) == 1:
            cls, field, role = next(iter(u))
            fname = re.sub(r'[^A-Za-z0-9_]', '_', field)
            out.append(dict(address=a, kind='function', namespace=cls, name='%s_%s' % (role, fname),
                            confidence='high', evidence='createProperty %ster of %s::%s (class_fields.csv)'
                            % (role, cls, field)))
    return out


def main():
    dry = '--dry' in sys.argv
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    if '--from-structure' in sys.argv:
        new = from_structure()
    else:
        _, new = read(args[0])
    ff, fmap = read(FMAP)
    nf, names = read(NAMES)
    tf, track = read(TRACK)
    fidx = {r['address'].lower(): r for r in fmap}
    tidx = {r['address'].lower(): r for r in track}
    have = {(r['address'].lower(), r['namespace'], r['name']) for r in names}
    does = {(r['address'].lower(), r['namespace'], r['name']) for r in names if r['confidence'] == 'does'}
    stats = dict(functions=0, labels=0, skipped=0, missing=0, tracker=0)
    for n in new:
        a = norm(n['address'])
        ns, nm = n['namespace'].strip(), n['name'].strip()
        if n['kind'] == 'label':
            if (a, ns, nm) in have:
                stats['skipped'] += 1
                continue
            names.append(dict(address=a, kind='label', namespace=ns, name=nm, confidence=n['confidence'],
                              evidence=n['evidence']))
            have.add((a, ns, nm))
            stats['labels'] += 1
            continue
        r = fidx.get(a)
        if r is None:
            print('not a function start:', a, ns, nm)
            stats['missing'] += 1
            continue
        cur = r['name']
        if DEFAULT.match(cur) or r['source'] == 'DEFAULT':
            newns, newname = ns, nm
        elif STRUCTURAL.match(cur):
            newns, newname = (r['namespace'] or ns), (nm if nm.startswith(cur) else cur + '_' + nm)
        elif (a, r['namespace'], cur) in does and n['confidence'] != 'does':
            m = re.match(r'(vfunc_\d+|shared_[0-9a-f]+)_', cur)
            newns, newname = (r['namespace'] or ns, nm if nm.startswith(m[0]) else m[0] + nm) if m else (ns, nm)
        else:
            if cur != nm:
                print('kept existing name %s %s::%s (wanted %s::%s)' % (a, r['namespace'], cur, ns, nm))
            stats['skipped'] += 1
            continue
        old_full = (r['namespace'] + '::' + cur) if r['namespace'] else cur
        r['name'], r['namespace'], r['source'] = newname, newns, 'USER_DEFINED'
        if (a, newns, newname) not in have:
            names.append(dict(address=a, kind='function', namespace=newns, name=newname,
                              confidence=n['confidence'], evidence=n['evidence']))
            have.add((a, newns, newname))
        t = tidx.get(a)
        if t is not None and (t['name'] == old_full or DEFAULT.match(t['name']) or t['name'] == cur):
            t['name'] = (newns + '::' + newname) if newns else newname
            stats['tracker'] += 1
        stats['functions'] += 1
    print(stats)
    if not dry:
        write(FMAP, ff, fmap)
        write(NAMES, nf, names)
        write(TRACK, tf, track)


if __name__ == '__main__':
    main()
