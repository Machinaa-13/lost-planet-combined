"""Build osf_classes.csv (explicit class IDs -> class names) for the OSF converter.

Input:  work\\structure\\type_ids.csv  (from work\\py\\type_ids.py)
Output: work\\osf\\osf_classes.csv     (id,name; explicit-ID classes only: units, think classes, controllers)

OSF files store unit / think / controller classes by their explicit MT type IDs, so only those are needed.
"""
import csv, os

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, '..', 'structure', 'type_ids.csv')
DST = os.path.join(HERE, 'osf_classes.csv')

rows = []
with open(SRC, newline='', encoding='utf-8') as f:
    for r in csv.DictReader(f):
        if r['id_source'] == 'explicit':
            rows.append((int(r['dti_id'], 16), r['class']))
rows.sort()
ids = [i for i, _ in rows]
assert len(ids) == len(set(ids)), 'explicit IDs must be unique'
with open(DST, 'w', newline='', encoding='utf-8') as f:
    w = csv.writer(f)
    w.writerow(['id', 'name'])
    for i, n in rows:
        w.writerow(['0x%08X' % i, n])
print('wrote', DST, len(rows), 'classes')
