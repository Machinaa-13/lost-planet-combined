"""Convert Lost Planet 2 XFS (version 8) files to readable JSON and back.

  python xfs_convert.py <file.66B45610>      -> writes <file>.json next to it
  python xfs_convert.py <file>.json           -> rebuilds the XFS file next to it (as <original name>.rebuilt)
Works on many files at once. Tested: 12/12 LP2 files rebuild byte-for-byte.
"""
import sys, os, json
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from xfs8 import XFS, to_json, from_json

for path in sys.argv[1:]:
    try:
        if path.lower().endswith('.json'):
            j = json.load(open(path, encoding='utf-8'))
            out = path[:-5] + '.rebuilt'
            open(out, 'wb').write(from_json(j))
        else:
            out = path + '.json'
            with open(out, 'w', encoding='utf-8') as f:
                json.dump(to_json(XFS(open(path, 'rb').read())), f, indent=1, ensure_ascii=False)
        print('OK   ', os.path.basename(path), '->', os.path.basename(out))
    except Exception as e:
        print('FAIL ', os.path.basename(path), ':', e)
