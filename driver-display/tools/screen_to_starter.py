"""Turns one of Driver Display's team screens (screens/<id>/screen.json + its page pictures) back into Dash Editor
elements, all seven pages, for the editor's starter layouts (2.3.11; was the Ferrari-only ferrari26_to_editor.py).
Values and labels go back from the game's text rules (left edge or centre, baseline, cap 1/1.1 of the drawn height)
to the editor's boxes; cells, bars and the ERS boxes come from the boxes they are; each page's grid picture becomes
a grey picture element. Prints the JS for the editor:  python tools/screen_to_starter.py <screen id> <JS NAME> > x.js"""
import base64
import io
import json
import os
import sys
from PIL import Image

SCREEN, NAME = sys.argv[1], sys.argv[2]
D = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'screens', SCREEN)
S = json.load(open(os.path.join(D, 'screen.json'), encoding='utf-8'))
F1W = {' ': 0.32, '%': 1.128, '+': 0.781, '-': 0.488, '.': 0.44, ':': 0.44, '/': 0.52, '0': 1.125, '1': 0.843,
       '2': 0.923, '3': 0.953, '4': 1.089, '5': 0.945, '6': 1.019, '7': 0.915, '8': 1.001, '9': 1.019}


def tw(s, cap):  # the old wide table: a box from it holds the game font's text (about 0.95 of it) with room to spare
    return sum(F1W.get(c, 1.05) for c in s) * cap


# the screen's value keys -> the editor's elements and the widest text each shows (helper/src/convert.rs leaf_of)
KEY = {'last': ('cur', '1:23.456'), 'cur': ('cur', '1:23.456'), 'pos': ('pos', 'P20'), 'dl': ('delta', '-0.213'),
       'spd': ('speed', '300'), 'unit': ('speed_unit', 'KPH'), 'rpm': ('rpm', '12000'), 'gear': ('gear', '8'),
       'sgear': ('sgear', '8'), 'lap': ('lap', '58'), 'togo': ('togo', '58'), 'tl': ('tl', '58:00'), 'bb': ('bb', '58%'),
       'fu': ('fu', '+0.42'), 'diff': ('diff', '100%'), 'st': ('st', '30'), 'ga': ('ca', '+12.204'),
       'gb': ('cb', '+12.204'), 'ca': ('code_a', 'WWW'), 'cb': ('code_b', 'WWW'), 'soc': ('soc', '100%'),
       'word': ('word', 'QUALIFYING'), 'pb': ('pb', '1:23.456'), 'rj': ('rj', 'P20'), 'pw': ('pwl', 'L22-25'),
       'sta': ('st', '30'), 'pwr': ('pwl', 'L22-25'),
       'tyn': ('tyn', 'MEDIUM'), 'pst': ('pst', '22.45 s'), 'wing': ('wing', 'YES'), 'scd': ('scd', '+0.512')}
CELL_ROLES = ('delta', 'lastsec', 'tband', 'wband', 'mode', 'kdep', 'khar', 'fuel')
KEYS_OUT = {k for k, _ in KEY.values()}
TYRES = ('tfl', 'tfr', 'trl', 'trr')
WEARS = ('wfl', 'wfr', 'wrl', 'wrr')


def inside(v, r):
    return r[0] - 2 <= v['x'] <= r[2] + 2 and r[1] <= v['y'] <= r[3] + 4


def hexc(c):
    return '#%02x%02x%02x' % tuple(c) if c else '#ffffff'


def rnd(b, e):
    if b.get('round'):
        e['radius'] = b['round']
    return e


pics = {}
out = []
skipped = set()
for st, P in S['pages'].items():
    E = []
    boxes = P['boxes']
    im = Image.open(os.path.join(D, P['pic'])).convert('L')
    buf = io.BytesIO()
    im.save(buf, 'PNG', optimize=True)
    url = 'data:image/png;base64,' + base64.b64encode(buf.getvalue()).decode()
    pics.setdefault(url, f'pic{len(pics)}')
    E.append(dict(element='picture', x=0, y=0, w=1280, h=720, picref=pics[url], name='grid lines'))
    bars = P.get('bars', [])
    bar_rects = []
    for b in bars:
        xs = [s_[0] for s_ in b['segs']] + [s_[2] for s_ in b['segs']]
        ys = [s_[1] for s_ in b['segs']] + [s_[3] for s_ in b['segs']]
        bar_rects.append([min(xs), min(ys), max(xs), max(ys)])
    # the MGU-K deploying / harvesting boxes: one editor element (split, or one box for both)
    kd = [b for b in boxes if b['role'] in ('kdep', 'khar')]
    ers = None
    if kd:
        ers = [min(b['rect'][0] for b in kd), min(b['rect'][1] for b in kd), max(b['rect'][2] for b in kd), max(b['rect'][3] for b in kd)]
        dep = next(b for b in kd if b['role'] == 'kdep')
        har = next(b for b in kd if b['role'] == 'khar')
        track = next((b['colour'] for b in boxes if b['role'] == 'static' and b['rect'] == ers), [36, 36, 36])
        E.append(dict(element='ers', x=ers[0], y=ers[1], w=ers[2] - ers[0], h=ers[3] - ers[1], colour=hexc(dep['colour']),
                      harvestColour=hexc(har['colour']), track=hexc(track), oneBox=dep['rect'] == har['rect']))
    # the deployment left this lap
    deps = [b['rect'] for b in boxes if b['role'] == 'deploy']
    for b in boxes:
        if b['role'] == 'deploy':
            r = b['rect']
            track = next((x['colour'] for x in boxes if x['role'] == 'static' and x['rect'] == r), [c // 3 for c in b['colour']])
            E.append(dict(element='deploy', x=r[0], y=r[1], w=r[2] - r[0], h=r[3] - r[1], colour=hexc(b['colour']), track=hexc(track)))
    for b in boxes:
        r, role = b['rect'], b['role']
        x, y, w, h = r[0], r[1], r[2] - r[0], r[3] - r[1]
        if role == 'static':
            if r == ers or r in bar_rects or r in deps:
                continue  # an ERS box's, a bar's or the deploy bar's own track
            held = [v for v in P['values'] if v['key'] == 'scs' and inside(v, r)]
            if held:  # a box holding the SC name (VSC / SC) is the SC box
                E.append(dict(element='scstatus', x=x, y=y, w=w, h=h))
                continue
            E.append(rnd(b, dict(element='box', x=x, y=y, w=w, h=h, colour=hexc(b['colour']))))
        elif role == 'mode':
            E.append(rnd(b, dict(element='straight', x=x, y=y, w=w, h=h, colour=hexc(b['colour']))))
        elif role == 'delta':
            E.append(rnd(b, dict(element='deltabox', x=x, y=y, w=w, h=h)))
        elif role == 'fuel':
            E.append(rnd(b, dict(element='fuelbox', x=x, y=y, w=w, h=h, colour=hexc(b['colour']))))
        elif role == 'lastsec':
            E.append(rnd(b, dict(element='lastsec', x=x, y=y, w=w, h=h)))
        elif role == 'tband':
            E.append(rnd(b, dict(element='tyres', x=x, y=y, w=w, h=h, corner=b['switch'][1:])))
        elif role == 'wband':
            E.append(rnd(b, dict(element='wears', x=x, y=y, w=w, h=h, corner=b['switch'])))
    has_pct = any(v['key'] == 'socc' for v in P['values'])
    for b, r in zip(bars, bar_rects):
        n = len(b['segs'])
        track = next((x['colour'] for x in boxes if x['role'] == 'static' and x['rect'] == r), [46, 57, 47])
        e = dict(element='fuelbar' if b.get('kind') == 'fuel' else 'battery', x=r[0], y=r[1], w=r[2] - r[0], h=r[3] - r[1],
                 segments=n, solid=n >= 40, vertical=b.get('axis') == 'v', colour=hexc(b['lit']), track=hexc(track))
        if b.get('kind') != 'fuel':
            e.update(showPct=has_pct, otMode='blue', otColour=hexc(b.get('ot') or [40, 112, 255]))
        E.append(e)
    cells = [b['rect'] for b in boxes if b['role'] in CELL_ROLES]
    for v in P['values']:
        k = v['key']
        if k in ('socc', 'scs', 'sec') or any(inside(v, r) for r in cells):
            continue  # drawn by its bar or cell
        # the drawn height; live text (not the gear's OSD_80) comes out about 1.08 of the build's model and a custom
        # screen's is made that much smaller (helper LIVE_SCALE): a box 1.08 taller keeps the screen's look in game
        hh = v['cap'] if v['style'] == 'OSD_80_bold' else v['cap'] * 1.1 * 1.08
        if k in TYRES or k in WEARS:  # a tyre temperature / wear drawn as coloured text, no cell
            w = tw('108' if k in TYRES else '100%', hh) * 1.02 + 6
            x = v['x'] - w / 2 if v['align'] == 'centre' else v['x']
            e = dict(element='tyres' if k in TYRES else 'wears', x=round(x), y=round(v['y'] - hh), w=round(w), h=round(hh),
                     corner=k[1:] if k in TYRES else k, textOnly=True)
            if not v.get('colours'):  # plain numbers (the SC pages' wear)
                e.update(plain=True, colour=hexc(v.get('colour')))
            E.append(e)
            continue
        if k in ('s1', 's2', 's3'):
            E.append(dict(element='sectors', x=round(v['x'] - 12), y=round(v['y'] - hh - 14), w=300, h=round(hh + 28), corner=k))
            continue
        if k not in KEY:
            skipped.add(k)
            continue
        key, sample = KEY[k]
        w = tw(sample, hh) * 1.02 + 6
        x = v['x'] - w / 2 if v['align'] == 'centre' else v['x']
        colour = '#0a0a0c' if v.get('dark') else hexc(v.get('colour'))
        e = dict(element=key, x=round(x), y=round(v['y'] - hh), w=round(w), h=round(hh),
                 align='centre' if v['align'] == 'centre' else 'left', colour=colour)
        if key == 'soc':
            e['otBlue'] = True
        if key in ('delta', 'fu', 'tyn') and not v.get('colours') and not v.get('dark'):
            e['plain'] = True  # the screen's own colour, not the game's green / red or the compound's
        E.append(e)
    for lb in P['labels']:
        if lb.get('colour') == 'ink':
            continue  # STRAIGHT: the badge draws it
        cap = lb['cap'] * 1.1
        h = cap / 0.8
        lw = tw(lb['text'], cap) + 6
        x = lb['x'] - lw / 2 if lb.get('align') == 'centre' else lb['x']
        # the game font is wider than the Bahnschrift the screen's label pictures were drawn in: a left-hand label
        # stops short of the value beside it (its text shrinks to fit, as the build does)
        ly0, ly1 = lb['y'] - h / 2 - cap / 2, lb['y'] + h / 2 - cap / 2
        if lb.get('align') != 'centre':
            for v in E:
                if v['element'] in KEYS_OUT and v['x'] > x and v['y'] < ly1 and v['y'] + v['h'] > ly0:
                    lw = max(min(lw, v['x'] - x - 8), 24)
        E.append(dict(element='label', x=round(x), y=round(lb['y'] - h / 2 - cap / 2), w=round(lw), h=round(h),
                      text=lb['text'], colour=hexc(lb.get('colour') or [255, 255, 255])))
    if st in 'de':
        c = S['car']
        E.append(dict(element='car', x=c[0], y=c[1], w=c[2] - c[0], h=c[3] - c[1]))
    for e in E:
        e['page'] = st
    out += E
# the screen's pop-up areas (every page)
for area in ('alert', 'popup'):
    r = S.get(area)
    if isinstance(r, list) and len(r) == 4:
        out.append(dict(element=area, x=r[0], y=r[1], w=r[2] - r[0], h=r[3] - r[1], page=None))
# one element for identical ones on several pages
merged = {}
for e in out:
    k = json.dumps({a: b for a, b in e.items() if a != 'page'}, sort_keys=True)
    m = merged.setdefault(k, dict({a: b for a, b in e.items() if a != 'page'}, pages=[]))
    if e['page'] is None:
        m['pages'] = list(S['pages'])
    else:
        m['pages'].append(e['page'])
els = list(merged.values())
order = {'picture': 0, 'box': 1}
els.sort(key=lambda e: order.get(e['element'], 2))
pfx = NAME + '_PICS'
sys.stdout.write(f'const {pfx} = ' + json.dumps({v: k for k, v in pics.items()}) + ';\n')
sys.stdout.write(f'const {NAME} = ' + json.dumps(els, separators=(',', ':')) + ';\n')
print(f'{SCREEN}: {len(els)} elements, {len(pics)} pictures; values with no editor element: {sorted(skipped)}', file=sys.stderr)
