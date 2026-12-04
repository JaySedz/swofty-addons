"""The layout converter, Python against Rust: each layout through tools/layout_to_screen.py (into a scratch screen
folder, removed after) and through `driver-display-helper selftest convert`; the screen.json specs compared value
by value (numbers equal) and the seven page pictures pixel by pixel.

usage: python selftest/convert_cmp.py <layout.json> [...]"""
import json
import os
import shutil
import subprocess
import sys
from PIL import Image, ImageChops

HELPER = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(HELPER)
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import layout_to_screen  # noqa: E402

EXE = os.path.join(HELPER, 'target', 'release', 'driver-display-helper.exe')


def diff(a, b, path='$'):
    """Where two specs differ (numbers compared as numbers), as a list of paths."""
    if isinstance(a, (int, float)) and isinstance(b, (int, float)) and not isinstance(a, bool) and not isinstance(b, bool):
        return [] if abs(a - b) < 1e-9 else [f'{path}: {a} != {b}']
    if type(a) is not type(b):
        return [f'{path}: {a!r} != {b!r}']
    if isinstance(a, dict):
        out = [f'{path}: keys {sorted(set(a) ^ set(b))}'] if set(a) != set(b) else []
        for k in a:
            if k in b:
                out += diff(a[k], b[k], f'{path}.{k}')
        return out
    if isinstance(a, list):
        if len(a) != len(b):
            return [f'{path}: {len(a)} items != {len(b)}']
        return [x for i, (p, q) in enumerate(zip(a, b)) for x in diff(p, q, f'{path}[{i}]')]
    return [] if a == b else [f'{path}: {a!r} != {b!r}']


bad = 0
for lp in sys.argv[1:]:
    lay = json.load(open(lp, encoding='utf-8'))
    sid = 'zz_cmp'
    py_dir = os.path.join(ROOT, 'screens', sid)
    rs_dir = os.path.join(HELPER, 'target', 'cmp_' + os.path.basename(lp).split('.')[0])
    try:
        layout_to_screen.convert(lay, sid, 'Compare')
        subprocess.run([EXE, 'selftest', 'convert', lp, sid, 'Compare', rs_dir], check=True)
        a = json.load(open(os.path.join(py_dir, 'screen.json'), encoding='utf-8'))
        b = json.load(open(os.path.join(rs_dir, 'screen.json'), encoding='utf-8'))
        d = diff(a, b)
        pics = []
        for st in 'rqsdept':
            pa = Image.open(os.path.join(py_dir, f'{st}_pic.png')).convert('L')
            pb = Image.open(os.path.join(rs_dir, f'{st}_pic.png')).convert('L')
            dd = ImageChops.difference(pa, pb)
            n = sum(1 for v in dd.get_flattened_data() if v)
            pics.append(f'{st}:{n}' + (f'(max {dd.getextrema()[1]})' if n else ''))
        same_pics = all(p.endswith(':0') for p in pics)
        print(f'{os.path.basename(lp)}: spec {"same" if not d else f"{len(d)} differences"}; pictures '
              f'{"same" if same_pics else "differ: " + " ".join(pics)}')
        for x in d[:12]:
            print('   ', x)
        bad += bool(d) + (not same_pics)
    finally:
        shutil.rmtree(py_dir, ignore_errors=True)
sys.exit(1 if bad else 0)
