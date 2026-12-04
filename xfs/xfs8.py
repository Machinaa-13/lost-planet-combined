"""XFS v8 reader for Lost Planet 2 (MT Framework).

Layout (worked out from LP2 files):
  header:   'XFS\0', u16 version (8), u16 unk, u32 classCount, u32 defSize
  defs:     at 0x10: classCount u32 offsets (relative to 0x10), then per class:
            u32 typeHash, u32 propCount, then propCount * 24-byte props:
            u32 nameOffset (relative to 0x10), u8 type, u8 attr, u16 size, 16 bytes unused
  data:     at 0x10 + defSize: one root object.
  object:   u16 (classIndex << 1 | 1), u16 instance, u32 size (counted from this field), then each prop:
            u32 count, then `count` values of the prop's type.
"""
import struct, sys, json

T_OBJ_A, T_OBJ = 1, 2
SCALARS = {
    3: ('<?', 1, 'bool'), 4: ('<B', 1, 'u8'), 5: ('<H', 2, 'u16'), 6: ('<I', 4, 'u32'),
    7: ('<Q', 8, 'u64'), 8: ('<b', 1, 's8'), 9: ('<h', 2, 's16'), 10: ('<i', 4, 's32'),
    11: ('<q', 8, 's64'), 12: ('<f', 4, 'f32'), 13: ('<d', 8, 'f64'),
}


class XFS:
    def __init__(self, data):
        self.d = data
        magic, self.version, self.unk, ncls, self.defsize = struct.unpack_from('<4sHHII', data, 0)
        if magic != b'XFS\0':
            raise ValueError('not an XFS file')
        base = 0x10
        offs = struct.unpack_from(f'<{ncls}I', data, base)
        self.classes = []
        for o in offs:
            p = base + o
            th, npr = struct.unpack_from('<II', data, p)
            props = []
            q = p + 8
            for _ in range(npr):
                no, t, attr, sz = struct.unpack_from('<IBBH', data, q)
                props.append({'name': self._cstr(base + no), 'type': t, 'attr': attr, 'size': sz})
                q += 24
            self.classes.append({'hash': th, 'props': props})
        self.pos = base + self.defsize
        self.root = self._obj()
        self.trailing = len(data) - self.pos

    def _cstr(self, o):
        e = self.d.index(b'\0', o)
        return self.d[o:e].decode('latin1')

    def _obj(self):
        start = self.pos
        hdr, inst = struct.unpack_from('<HH', self.d, self.pos)
        self.pos += 4
        if not hdr & 1:
            # empty pointer; LP2 writes these as 0xFFFE, keep the raw value so files rebuild exactly
            return None if (hdr, inst) == (0, 0) else {'_null': hdr, '_inst': inst}
        size = struct.unpack_from('<I', self.d, self.pos)[0]
        size_at = self.pos
        self.pos += 4
        cls = self.classes[hdr >> 1]
        out = {'_class': f'{cls["hash"]:08x}', '_inst': inst}
        for pr in cls['props']:
            count = struct.unpack_from('<I', self.d, self.pos)[0]
            self.pos += 4
            vals = [self._val(pr) for _ in range(count)]
            out[pr['name']] = vals if (pr['attr'] & 0x20 or count != 1) else vals[0]
        if self.pos != size_at + size:
            raise ValueError(f'object at {start:#x}: read {self.pos - size_at} bytes, header says {size}')
        return out

    def _val(self, pr):
        t = pr['type']
        if t in (T_OBJ, T_OBJ_A):
            return self._obj()
        if t in SCALARS:
            fmt, n, _ = SCALARS[t]
            v = struct.unpack_from(fmt, self.d, self.pos)[0]
            self.pos += n
            return v
        if t == 14:
            e = self.d.index(b'\0', self.pos)
            s = self.d[self.pos:e].decode('latin1')
            self.pos = e + 1
            return s
        if t == 18:   # rect: 4 x s32 (added by Squad 2026-11-02 for rThinkPlanAI)
            v = struct.unpack_from('<4i', self.d, self.pos)
            self.pos += 16
            return {'rect': list(v)}
        if t == 20:
            v = struct.unpack_from('<4f', self.d, self.pos)
            self.pos += 16
            return list(v)   # x, y, z, w (w kept so files rebuild exactly)
        raise ValueError(f'unknown type {t} for {pr["name"]} at {self.pos:#x}')


if __name__ == '__main__':
    for path in sys.argv[1:]:
        x = XFS(open(path, 'rb').read())
        print(f'{path.split("/")[-1]}: {len(x.classes)} classes, parsed OK, {x.trailing} trailing bytes')


# ---------------- writing (JSON -> XFS) ----------------
import base64

def to_json(x):
    """Readable JSON. The header + type definitions travel along untouched so the file can be rebuilt."""
    return {
        '_format': 'LP2 XFS v8',
        '_header_and_defs': base64.b64encode(x.d[:0x10 + x.defsize]).decode(),
        'root': x.root,
    }

def from_json(j):
    head = base64.b64decode(j['_header_and_defs'])
    x = XFS.__new__(XFS)            # reuse the def parser on the stored header
    x.d = head + b'\0' * 8
    magic, x.version, x.unk, ncls, x.defsize = struct.unpack_from('<4sHHII', x.d, 0)
    base = 0x10
    offs = struct.unpack_from(f'<{ncls}I', x.d, base)
    x.classes = []
    for o in offs:
        p = base + o
        th, npr = struct.unpack_from('<II', x.d, p)
        props, q = [], p + 8
        for _ in range(npr):
            no, t, attr, sz = struct.unpack_from('<IBBH', x.d, q)
            props.append({'name': x._cstr(base + no), 'type': t, 'attr': attr, 'size': sz})
            q += 24
        x.classes.append({'hash': th, 'props': props})
    by_hash = {f'{c["hash"]:08x}': i for i, c in enumerate(x.classes)}
    out = bytearray(head)

    def wobj(o):
        if o is None:
            out.extend(struct.pack('<HH', 0, 0)); return
        if '_null' in o:
            out.extend(struct.pack('<HH', o['_null'], o.get('_inst', 0))); return
        ci = by_hash[o['_class']]
        out.extend(struct.pack('<HH', (ci << 1) | 1, o.get('_inst', 0)))
        size_at = len(out); out.extend(b'\0\0\0\0')
        for pr in x.classes[ci]['props']:
            v = o[pr['name']]
            vals = v if (pr['attr'] & 0x20 or isinstance(v, list) and pr['type'] != 20) else [v]
            if pr['type'] == 20 and v and not isinstance(v[0], list) and not (pr['attr'] & 0x20):
                vals = [v]
            out.extend(struct.pack('<I', len(vals)))
            for val in vals:
                wval(pr, val)
        struct.pack_into('<I', out, size_at, len(out) - size_at)

    def wval(pr, v):
        t = pr['type']
        if t in (T_OBJ, T_OBJ_A): wobj(v)
        elif t in SCALARS: out.extend(struct.pack(SCALARS[t][0], v))
        elif t == 14: out.extend(v.encode('latin1') + b'\0')
        elif t == 18: out.extend(struct.pack('<4i', *v['rect']))
        elif t == 20: out.extend(struct.pack('<4f', *(list(v) + [0.0] * (4 - len(v)))))
        else: raise ValueError(f'cannot write type {t}')

    wobj(j['root'])
    return bytes(out)
