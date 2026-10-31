"""Lost Planet 2 rObjSet (.osf, archive type 711BD05E) <-> readable JSON.

Usage
  python osf.py <file.711BD05E | file.osf> ...   -> writes <file>.json next to it
  python osf.py <file>.json ...                   -> rebuilds <file without .json>.rebuilt next to it
  python osf.py selftest <folder> ...             -> round-trips every .711BD05E / .osf under the folders
                                                     (OSF -> JSON text -> OSF) and checks byte-for-byte

Layout and field meanings: notes\\osf.md. Class names come from osf_classes.csv next to this file
(explicit MT class IDs; regenerate with work\\osf\\make_class_table.py). Without it IDs stay hex.
Python 3 standard library only.
"""
import csv, json, math, os, re, struct, sys

TOOL = 'osf.py 1.0'
MAGIC = b'OSF\x00'
HEADER_SIZE = 0x30
GROUPS = 128
KINDS = ['Hm', 'Vs', 'Ak', 'Om', 'Wp']                 # order of the record arrays (= rObjSetXml mHm/Vs/Ak/Om/WpSetData)
REC_SIZE = {'Hm': 0x130, 'Vs': 0x140, 'Ak': 0x120, 'Om': 0x120, 'Wp': 0x120}

# ---------------------------------------------------------------- class names
_ID2NAME, _NAME2ID = {}, {}


def _load_classes():
    p = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'osf_classes.csv')
    if not os.path.exists(p):
        return
    with open(p, newline='', encoding='utf-8') as f:
        for r in csv.DictReader(f):
            i = int(r['id'], 16)
            _ID2NAME[i] = r['name']
            _NAME2ID[r['name']] = i


_load_classes()


def id_to_json(v):
    """u32 class ID -> class name if known, 0 -> 0, else hex string."""
    if v in _ID2NAME:
        return _ID2NAME[v]
    if v in (0, 0xFFFFFFFF):
        return 0 if v == 0 else -1
    return '0x%08X' % v


def id_from_json(v):
    if isinstance(v, int):
        return v & 0xFFFFFFFF
    if isinstance(v, str):
        if v.lower().startswith('0x') or v.lower().startswith('-0x'):
            return int(v, 16) & 0xFFFFFFFF
        if v in _NAME2ID:
            return _NAME2ID[v]
    raise ValueError('unknown class name %r (not in osf_classes.csv; use a hex ID like "0x030D0000")' % (v,))


# ---------------------------------------------------------------- floats
def f32_to_json(b):
    """4 bytes -> shortest decimal that packs back to the same float32 (exact round trip)."""
    v = struct.unpack('<f', b)[0]
    if not math.isfinite(v):
        return {'f32hex': b.hex()}
    for p in range(1, 10):
        s = float('%.*g' % (p, v))
        if struct.pack('<f', s) == b:
            return s
    return v


def f32_from_json(v):
    if isinstance(v, dict):
        return bytes.fromhex(v['f32hex'])
    return struct.pack('<f', float(v))


# ---------------------------------------------------------------- record layouts
# (offset, key, type). Keys with a dot go into a sub-object. Keys starting with '_pad' are bytes that are
# zero in every sample; they are written to JSON only when non-zero.
def _uchar(off, name):
    return [(off, name + '.enable', 'u8'), (off + 1, name + '.class', 'unit3'), (off + 4, name + '.kind', 'u8')]


BASE = [
    (0x00, '_kind', 'u32'),                 # 0 Hm, 1 Vs, 2 Ak, 3 Om, 4 Wp; always the array the record is in
    (0x04, 'group', 's32'),                 # groupNo, 0..127; index into the group table
    (0x08, 'controlStatus', 'u32'),
    (0x0C, 'control.enable', 'u8'),         # cUcontrolCreateParam
    (0x0D, 'control.ctrl', 'ctrl'),         #   controller: byte 1 of uCtrl* ID (08 uCtrlEnemy, 20 uCtrlOm)
    (0x0E, 'control._pad0E', 'pad2'),
    (0x10, 'control.think', 'id32'),        #   think class (explicit ID)
    (0x14, 'control.boss', 'u8'),           #   mIsBoss
    (0x15, 'control._pad15', 'pad3'),
] + _uchar(0x18, 'unit') + [               # cUcharcterCreateParam: the unit class to spawn
    (0x1D, 'unit._pad1D', 'pad3'),
    (0x20, 'parent.enable', 'u8'),          # cUcharcterParentParam: attach to another set entry
    (0x21, 'parent._pad21', 'pad3'),
    (0x24, 'parent.objSetId', 'pkind'),     #   mParentObjSetId: array the parent is in (Hm..Wp)
    (0x28, 'parent.setNo', 's32'),          #   mParentSetNo: parent's "id" (slot number); may be in another OSF
    (0x2C, 'parent.jntNo', 's32'),          #   mParentJntNo: joint on the parent, -1 none
    (0x30, 'outline.enable', 'u8'),         # cUcharcterGoalTargetOutlineFilterParam
    (0x31, 'outline.setType', 'u8'),
    (0x32, 'outline.setCkNum', 'u8'),
    (0x33, 'outline.clrType', 'u8'),
    (0x34, 'outline.clrCkNum', 'u8'),
    (0x35, '_pad35', 'pad11'),
    (0x40, 'position', 'vec'),
    (0x50, 'angle', 'vec'),                 # degrees
    (0x60, 'scale', 'vec'),
    (0x70, 'setSplit', 'u8'),               # mSetSplit
    (0x71, 'setPS3', 'u8'),                 # mSetPS3
    (0x72, '_pad72', 'pad2'),               # (mSignInTool is not exported)
    (0x74, 'userData', 'u32x16'),           # mUserData[0..15], meaning depends on the think class
    (0xB4, '_padB4', 'pad12'),
    (0xC0, 'userPos', 'vecx5'),             # mUserPos[0..4]
    (0x110, 'id', 'u32'),                   # slot number in the editor's 512-entry array (rises, may have gaps)
    (0x114, '_pad114', 'pad12'),
]
EXTRA = {
    'Hm': _uchar(0x120, 'rightArm') + _uchar(0x125, 'leftArm') + _uchar(0x12A, 'reserve') + [
        (0x12F, 'crossNo', 'u8'),
    ],
    'Vs': _uchar(0x120, 'rightArm') + _uchar(0x125, 'leftArm') + _uchar(0x12A, 'rightShoulder') +
          _uchar(0x12F, 'leftShoulder') + [
        (0x134, 'riderParam', 's32'),       # 0..511: index into this file's Hm list (the pilot); -1 none; >=512 kept as is
        (0x138, 'akRiderParam', 'id32'),    # Akrid unit class (uAk..), -1 none
        (0x13C, '_pad13C', 'pad4'),
    ],
    'Ak': [], 'Om': [], 'Wp': [],
}
LAYOUT = {k: BASE + EXTRA[k] for k in KINDS}
TYPE_SIZE = {'u8': 1, 'u32': 4, 's32': 4, 'ctrl': 1, 'id32': 4, 'unit3': 3, 'pkind': 4,
             'vec': 16, 'u32x16': 64, 'vecx5': 80}


def _size(t):
    return int(t[3:]) if t.startswith('pad') else TYPE_SIZE[t]


for _k, _lay in LAYOUT.items():         # layouts must tile the record exactly
    _o = 0
    for _off, _key, _t in _lay:
        assert _off == _o, (_k, _key, hex(_off), hex(_o))
        _o += _size(_t)
    assert _o == REC_SIZE[_k], (_k, hex(_o))


def _vec_to_json(b):
    v = [f32_to_json(b[i:i + 4]) for i in range(0, 16, 4)]
    return v if b[12:16] != b'\0\0\0\0' else v[:3]


def _vec_from_json(v):
    out = b''.join(f32_from_json(x) for x in v)
    return out + b'\0' * (16 - len(out))


def _unit3_to_json(b):
    return id_to_json((b[0] << 24) | (b[1] << 16) | (b[2] << 8))


def _unit3_from_json(v):
    i = id_from_json(v)
    if i & 0xFF:
        raise ValueError('unit class %r has a non-zero low byte; cannot be stored in 3 bytes' % (v,))
    return bytes([(i >> 24) & 0xFF, (i >> 16) & 0xFF, (i >> 8) & 0xFF])


def decode_field(t, b, rec):
    if t == 'u8':
        return b[0]
    if t == 'u32':
        return struct.unpack('<I', b)[0]
    if t == 's32':
        return struct.unpack('<i', b)[0]
    if t == 'ctrl':
        return id_to_json(0x10000000 | (b[0] << 16)) if b[0] else 0
    if t == 'id32':
        return id_to_json(struct.unpack('<I', b)[0])
    if t == 'unit3':
        return _unit3_to_json(b)
    if t == 'pkind':
        v = struct.unpack('<i', b)[0]
        return KINDS[v] if (rec.get('parent', {}).get('enable') and 0 <= v < 5) else v
    if t == 'vec':
        return _vec_to_json(b)
    if t == 'u32x16':
        return list(struct.unpack('<16I', b))
    if t == 'vecx5':
        return [_vec_to_json(b[i:i + 16]) for i in range(0, 80, 16)]
    if t.startswith('pad'):
        return b.hex()
    raise KeyError(t)


def encode_field(t, v):
    if t == 'u8':
        return struct.pack('<B', int(v))
    if t == 'u32':
        return struct.pack('<I', int(v) & 0xFFFFFFFF)
    if t == 's32':
        return struct.pack('<i', int(v))
    if t == 'ctrl':
        if isinstance(v, int):
            return bytes([v])
        return bytes([(id_from_json(v) >> 16) & 0xFF])
    if t == 'id32':
        return struct.pack('<I', id_from_json(v))
    if t == 'unit3':
        return _unit3_from_json(v)
    if t == 'pkind':
        return struct.pack('<i', KINDS.index(v) if isinstance(v, str) else int(v))
    if t == 'vec':
        return _vec_from_json(v)
    if t == 'u32x16':
        assert len(v) == 16
        return struct.pack('<16I', *[int(x) & 0xFFFFFFFF for x in v])
    if t == 'vecx5':
        assert len(v) == 5
        return b''.join(_vec_from_json(x) for x in v)
    if t.startswith('pad'):
        b = bytes.fromhex(v)
        assert len(b) == _size(t), 'pad field has the wrong length'
        return b
    raise KeyError(t)


def decode_record(kind, b):
    rec = {}
    for off, key, t in LAYOUT[kind]:
        raw = b[off:off + _size(t)]
        if key == '_kind':
            if struct.unpack('<I', raw)[0] != KINDS.index(kind):
                rec['_kind'] = struct.unpack('<I', raw)[0]
            continue
        if t.startswith('pad') and raw == b'\0' * len(raw):
            continue
        val = decode_field(t, raw, rec)
        parts = key.split('.')
        d = rec
        for p in parts[:-1]:
            d = d.setdefault(p, {})
        d[parts[-1]] = val
    return rec


def encode_record(kind, rec):
    out = bytearray()
    for off, key, t in LAYOUT[kind]:
        if key == '_kind':
            out += struct.pack('<I', rec.get('_kind', KINDS.index(kind)))
            continue
        d = rec
        for p in key.split('.'):
            d = d.get(p) if isinstance(d, dict) else None
            if d is None:
                break
        if d is None:
            if t.startswith('pad'):
                out += b'\0' * _size(t)
                continue
            raise ValueError('%s record is missing field %r' % (kind, key))
        out += encode_field(t, d)
    assert len(out) == REC_SIZE[kind]
    return bytes(out)


# ---------------------------------------------------------------- whole file
def _member_name(it):
    k, i = it >> 16, it & 0xFFFF
    return '%s[%d]' % (KINDS[k], i) if k < 5 else '0x%08X' % it


def _member_from(s):
    m = re.fullmatch(r'(Hm|Vs|Ak|Om|Wp)\[(\d+)\]', s.strip())
    if m:
        return (KINDS.index(m.group(1)) << 16) | int(m.group(2))
    return int(s, 16)


def parse(data):
    """OSF bytes -> dict (raw structure, before derived parts are dropped)."""
    if data[:4] != MAGIC:
        raise ValueError('not an OSF file (magic %r)' % data[:4])
    version = struct.unpack_from('<I', data, 4)[0]
    counts = struct.unpack_from('<5H', data, 8)
    pool, ntail = struct.unpack_from('<2H', data, 0x12)
    reserved = data[0x16:HEADER_SIZE]
    off = HEADER_SIZE
    sets = {}
    for k, n in zip(KINDS, counts):
        sets[k] = []
        for i in range(n):
            sets[k].append(decode_record(k, data[off:off + REC_SIZE[k]]))
            off += REC_SIZE[k]
    words = struct.unpack_from('<%dI' % pool, data, off)
    off += pool * 4
    groups = []
    for g in range(GROUPS):
        o = words[g]
        a, b, n = words[o:o + 3]
        groups.append({'number': a, 'interval': b, 'members': [_member_name(x) for x in words[o + 3:o + 3 + n]],
                       '_offset': o})
    units = [id_to_json(x) for x in struct.unpack_from('<%dI' % ntail, data, off)]
    off += ntail * 4
    trailing = data[off:]
    return dict(version=version, reserved=reserved, sets=sets, groups=groups, units=units, trailing=trailing)


def derive_groups(sets):
    members = [[] for _ in range(GROUPS)]
    for k in KINDS:
        for i, r in enumerate(sets.get(k, [])):
            g = r['group']
            if not 0 <= g < GROUPS:
                raise ValueError('%s[%d] has group %d outside 0..127' % (k, i, g))
            members[g].append('%s[%d]' % (k, i))
    return members


def derive_units(sets):
    """Unit list as the game's exporter (rObjSetXml, 0x00FD9380) builds it: every record's unit class
    (enabled or not), first appearance order, Hm..Wp."""
    out = []
    for k in KINDS:
        for r in sets.get(k, []):
            uid = id_from_json(r['unit']['class'])
            if uid not in out:
                out.append(uid)
    return [id_to_json(x) for x in out]


def build(j):
    """JSON dict -> OSF bytes."""
    sets = j['sets']
    body = bytearray()
    counts = []
    for k in KINDS:
        lst = sets.get(k, [])
        counts.append(len(lst))
        for r in lst:
            body += encode_record(k, r)
    # group table: explicit "groups" (list of 128) or derived from each record's group number
    if 'groups' in j:
        gl = [(g.get('number', 0), g.get('interval', 0), [_member_from(m) for m in g.get('members', [])]) for g in j['groups']]
        if len(gl) != GROUPS:
            raise ValueError('"groups" must list all 128 groups')
    else:
        params = j.get('group_params', {})
        mem = derive_groups(sets)
        gl = []
        for g in range(GROUPS):
            a, b = params.get(str(g), [0, 0])
            gl.append((a, b, [_member_from(m) for m in mem[g]]))
    offs, blob, pos = [], [], GROUPS
    for a, b, m in gl:
        offs.append(pos)
        blob += [a, b, len(m)] + m
        pos += 3 + len(m)
    words = offs + blob
    units = j['units'] if 'units' in j else derive_units(sets)
    units = [id_from_json(u) for u in units]
    if pos > 0xFFFF or len(units) > 0xFFFF or max(counts) > 0xFFFF:
        raise ValueError('too many entries for the u16 header fields')
    reserved = bytes.fromhex(j.get('header_reserved', '')) or b'\0' * (HEADER_SIZE - 0x16)
    hdr = MAGIC + struct.pack('<I5H2H', int(j.get('version', '0x20090728'), 16), *counts, pos, len(units)) + reserved
    assert len(hdr) == HEADER_SIZE
    out = hdr + bytes(body) + struct.pack('<%dI' % len(words), *words) + struct.pack('<%dI' % len(units), *units)
    return out + bytes.fromhex(j.get('trailing_bytes', ''))


def to_json(data):
    """OSF bytes -> JSON-ready dict. Group table and unit list are left out when they can be rebuilt from the
    records (true for every LP2 sample); otherwise they are written out explicitly."""
    p = parse(data)
    j = {'format': 'LP2 rObjSet (OSF)', 'tool': TOOL, 'version': '0x%08X' % p['version']}
    if p['reserved'] != b'\0' * len(p['reserved']):
        j['header_reserved'] = p['reserved'].hex()
    j['sets'] = {}
    for k in KINDS:
        lst = []
        for i, r in enumerate(p['sets'][k]):
            lst.append(dict([('#', i)] + list(r.items())))     # '#' = array index, informational only
        j['sets'][k] = lst
    if p['trailing']:
        j['trailing_bytes'] = p['trailing'].hex()
    params = {str(g): [x['number'], x['interval']] for g, x in enumerate(p['groups']) if x['number'] or x['interval']}
    if params:
        j['group_params'] = params
    if build(j) != data:          # derived group table or unit list differs: store them explicitly
        j.pop('group_params', None)
        j['groups'] = [{'no': g, 'number': x['number'], 'interval': x['interval'], 'members': x['members']}
                       for g, x in enumerate(p['groups'])]
        if build(j) != data:
            j['units'] = p['units']
        if build(j) != data:
            raise ValueError('internal: JSON does not rebuild the file byte-for-byte')
    return j


def from_json(j):
    return build(j)


def dumps(j, indent=0):
    """JSON text; small objects and lists without nested objects (vectors, sub-params) stay on one line."""
    def flat(o):
        return json.dumps(o, ensure_ascii=False, separators=(', ', ': '))

    def simple(o):
        vals = o.values() if isinstance(o, dict) else o
        return all(not isinstance(v, dict) and not (isinstance(v, list) and any(isinstance(x, (list, dict)) for x in v))
                   for v in vals)

    pad, pad1 = ' ' * indent, ' ' * (indent + 1)
    if isinstance(j, (dict, list)) and (not j or (simple(j) and len(flat(j)) <= 110)):
        return flat(j)
    if isinstance(j, dict):
        items = [pad1 + json.dumps(k, ensure_ascii=False) + ': ' + dumps(v, indent + 1) for k, v in j.items()]
        return '{\n' + ',\n'.join(items) + '\n' + pad + '}'
    if isinstance(j, list):
        return '[\n' + ',\n'.join(pad1 + dumps(v, indent + 1) for v in j) + '\n' + pad + ']'
    return flat(j)


# ---------------------------------------------------------------- CLI
def is_osf_name(p):
    return p.lower().endswith('.711bd05e') or p.lower().endswith('.osf')


def selftest(folders):
    n = ok = 0
    for folder in folders:
        for dp, _, fs in os.walk(folder):
            for f in sorted(fs):
                if not is_osf_name(f):
                    continue
                path = os.path.join(dp, f)
                n += 1
                data = open(path, 'rb').read()
                try:
                    re_ = from_json(json.loads(dumps(to_json(data))))
                    if re_ == data:
                        ok += 1
                    else:
                        i = next((k for k in range(min(len(re_), len(data))) if re_[k] != data[k]), min(len(re_), len(data)))
                        print('FAIL ', path, ': differs at 0x%x (sizes %d / %d)' % (i, len(data), len(re_)))
                except Exception as e:
                    print('FAIL ', path, ':', e)
    print('selftest: %d / %d OSF files rebuilt byte-for-byte' % (ok, n))
    return ok == n


def main(argv):
    if not argv:
        print(__doc__)
        return 1
    if argv[0].lower() == 'selftest':
        return 0 if selftest(argv[1:] or ['.']) else 1
    bad = 0
    for path in argv:
        try:
            if path.lower().endswith('.json'):
                j = json.load(open(path, encoding='utf-8'))
                out = path[:-5] + '.rebuilt'
                open(out, 'wb').write(from_json(j))
            elif os.path.isdir(path):
                print('SKIP ', path, ': folder (use "selftest" for folders)')
                continue
            else:
                out = path + '.json'
                with open(out, 'w', encoding='utf-8') as f:
                    f.write(dumps(to_json(open(path, 'rb').read())))
            print('OK   ', os.path.basename(path), '->', os.path.basename(out))
        except Exception as e:
            bad += 1
            print('FAIL ', os.path.basename(path), ':', e)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
