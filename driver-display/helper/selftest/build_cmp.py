"""The whole screen build, Python against Rust, for a screen in screens/ (default f26edit): tools/build_ui.py builds it
(into ui/<id>, as build_all does) with every text PIL draws into a picture recorded as its own layer
(target/build_cmp/oracle/text_NNN.png); `driver-display-helper selftest build` builds it again using those layers; every
written file is compared byte for byte (ops.json without the Ferrari wheel fix's two ops, which build_all keeps once).
Then the helper's own font rendering of the same texts is compared with PIL's, by pixels.

usage: python selftest/build_cmp.py [screen id] ["<F1 25 folder>"]"""
import json
import os
import subprocess
import sys

HELPER = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(HELPER)
SID = sys.argv[1] if len(sys.argv) > 1 else 'f26edit'
GAME = sys.argv[2] if len(sys.argv) > 2 else r'E:\Steam\steamapps\common\F1 25'
OUT = os.path.join(HELPER, 'target', 'build_cmp')
ORACLE = os.path.join(OUT, 'oracle')
EXE = os.path.join(HELPER, 'target', 'release', 'driver-display-helper.exe')
os.makedirs(ORACLE, exist_ok=True)
for f in os.listdir(ORACLE):
    os.remove(os.path.join(ORACLE, f))

sys.argv = [sys.argv[0], GAME]
os.environ['DD_SCREEN'] = SID
sys.path.insert(0, os.path.join(ROOT, 'tools'))
from PIL import Image, ImageChops, ImageDraw  # noqa: E402

_text = ImageDraw.ImageDraw.text
calls = []


def recording_text(self, xy, text, *a, **kw):
    """Draws the text alone on a blank picture of the same size (its coverage layer) and keeps it, then as usual."""
    layer = Image.new('L', self._image.size, 0)
    _text(ImageDraw.Draw(layer), xy, text, *a, **kw)
    n = len(calls)
    layer.save(os.path.join(ORACLE, f'text_{n:03d}.png'))
    font = kw.get('font')
    calls.append(dict(xy=list(xy), text=text, size=getattr(font, 'size', None), anchor=kw.get('anchor'), shape=self._image.size))
    return _text(self, xy, text, *a, **kw)


ImageDraw.ImageDraw.text = recording_text
import build_ui  # noqa: E402

build_ui.main()
json.dump(calls, open(os.path.join(OUT, 'oracle_calls.json'), 'w'), indent=1)

rs = os.path.join(OUT, 'rust')
subprocess.run([EXE, 'selftest', 'build', GAME, os.path.join(ROOT, 'build', 'stock'), os.path.join(ROOT, 'screens', SID), SID,
                ORACLE, rs], check=True)
outp = f'ui/{SID}'
py_ops = json.load(open(os.path.join(ROOT, outp, 'ops.json')))
py_ops['ops'] = [o for o in py_ops['ops'] if 'ferrari_screen' not in (o.get('when') or {})]
rs_ops = json.load(open(os.path.join(rs, outp, 'ops.json')))
used = {s for o in py_ops['ops'] for s in o.get('sources', [o.get('source')]) if s}
bad = []
for rel in sorted(used):
    a = open(os.path.join(ROOT, rel), 'rb').read()
    p = os.path.join(rs, rel)
    if not os.path.exists(p):
        bad.append(f'{rel}: not made by the Rust build')
        continue
    if open(p, 'rb').read() != a:
        bad.append(f'{rel}: different')
extra = {f'{outp}/tex/{n}' for n in os.listdir(os.path.join(rs, outp, 'tex'))} - used
if extra:
    bad.append(f'{len(extra)} file(s) only the Rust build made: {sorted(extra)[:5]}')
if py_ops != rs_ops:
    a, b = py_ops['ops'], rs_ops['ops']
    first = next((i for i in range(min(len(a), len(b))) if a[i] != b[i]), min(len(a), len(b)))
    bad.append(f'ops differ ({len(a)} / {len(b)}), first at {first}: {a[first] if first < len(a) else None} / {b[first] if first < len(b) else None}')
py_shared = json.load(open(os.path.join(ROOT, outp, 'tp_shared.json')))
if py_shared != json.load(open(os.path.join(rs, outp, 'tp_shared.json'))):
    bad.append('tp_shared differs')
print(f'{SID}: {len(used)} files and the ops compared with the PIL text layers: ' + ('all the same' if not bad else f'{len(bad)} problem(s)'))
for x in bad[:20]:
    print('   ', x)

# the helper's own text rendering against PIL's layers
fr = os.path.join(OUT, 'font_render')
os.makedirs(fr, exist_ok=True)
worst = 0
for i, c in enumerate(calls):
    if c['size'] is None:
        continue
    p = os.path.join(fr, f'text_{i:03d}.png')
    subprocess.run([EXE, 'selftest', 'text', p, str(c['shape'][0]), str(c['shape'][1]), str(c['xy'][0]), str(c['xy'][1]),
                    c['text'], str(c['size']), c['anchor'] or 'la'], check=True)
    a = Image.open(os.path.join(ORACLE, f'text_{i:03d}.png')).convert('L')
    b = Image.open(p).convert('L')
    d = ImageChops.difference(a, b)
    hist = d.histogram()
    ink = sum(hist[1:]) and sum(1 for v in a.get_flattened_data() if v)
    big = sum(hist[64:])
    worst = max(worst, big / max(1, ink))
    print(f'  text {i:2d} {c["text"]!r:24} {c["size"]:3d}px: {big} of {ink} inked pixels differ by 64+, max {d.getextrema()[1]}')
print(f'font rendering: worst {worst:.1%} of a text\'s pixels differ by a quarter or more')
sys.exit(1 if bad else 0)
