"""2.0.1: turn a Dash Editor layout (format dd-layout-1: the editor's Export layout) into a Driver Display screen
(screens/<id>/screen.json, format 2, plus its page pictures), for tools/build_all.py to build like the team screens.

usage: python tools/layout_to_screen.py <layout.json> <screen id> "<Screen setting label>"

How the editor's elements become the screen:
- grey/white/black boxes and lines are painted into each page's picture (drawn white-tinted by the game: black is
  see-through), so a grid of cells costs one picture; coloured boxes become the screen's static boxes and are cut out
  of the picture
- live values become the screen's values (the plugin's leaves), placed by the game's text rules: a left edge (or the
  centre) and a baseline, the cap height asked for 1/1.1 of the height drawn; right-aligned text is placed by its width
- tyre temperature / wear cells become tband / wband boxes with their black-on-colour numbers
- labels become pictures (labels_as_pictures); the alert area becomes the screen's alert panel
The editor's preview widths come from the F1 Display font's measurements (F1W); the same table places text here."""
import json
import os
import sys
from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PAGES = 'rqsdept'
SC_PAGES = 'set'
# each character's width in cap heights (the F1 Display Bold measurements the editor uses)
F1W = {' ': 0.32, '!': 0.448, '"': 0.72, '#': 1.111, '$': 1.003, '%': 1.128, '&': 1.085, "'": 0.413, '(': 0.596,
       ')': 0.596, '*': 0.697, '+': 0.781, ',': 0.379, '-': 0.488, '.': 0.44, '/': 0.52, '0': 1.125, '1': 0.843,
       '2': 0.923, '3': 0.953, '4': 1.089, '5': 0.945, '6': 1.019, '7': 0.915, '8': 1.001, '9': 1.019, ':': 0.44,
       ';': 0.396, '<': 0.628, '=': 0.701, '>': 0.628, '?': 0.835, '@': 1.117, 'A': 1.187, 'B': 1.063, 'C': 0.961,
       'D': 1.133, 'E': 0.997, 'F': 0.955, 'G': 1.14, 'H': 1.18, 'I': 0.453, 'J': 0.843, 'K': 1.073, 'L': 0.901,
       'M': 1.547, 'N': 1.295, 'O': 1.165, 'P': 1.037, 'Q': 1.165, 'R': 1.077, 'S': 1.003, 'T': 1.093, 'U': 1.133,
       'V': 1.08, 'W': 1.627, 'X': 1.124, 'Y': 1.067, 'Z': 0.959}


def text_w(s, cap):
    return sum(F1W.get(ch, F1W.get(ch.upper(), 1.0)) for ch in str(s)) * cap


GAME_H = 1.1  # the game draws OSD_24_bold about 1.1 times the cap height asked for
# the editor's live values: the plugin's leaf, the widest text it writes (for fitting and right alignment)
LEAF = {
    'speed': ('@speed_str', '300'), 'speed_unit': ('@speed_unit', 'KPH'), 'gear': ('gear', '8'), 'sgear': ('sgear', '8'),
    'rpm': ('fp_rev', '12000'), 'cur': ('cur', '1:23.456'), 'last': ('fp_last', '1:23.456'), 'pb': ('fp_pb', '1:23.456'),
    'delta': ('fp_delta', '-0.213'), 'pos': ('pos', 'P20'), 'lap': ('fp_lap', '58'), 'togo': ('fp_togo', '58'),
    'tl': ('sess_left', '58:00'), 'st': ('fp_stint', '30'), 'bb': ('bbal', '58%'), 'diff': ('diff', '100%'),
    'fu': ('fuel', '+0.42'), 'ca': ('fp_gap0', '+12.204'), 'cb': ('fp_gap1', '+12.204'), 'word': ('fp_word', 'QUALIFYING'),
    'rj': ('rejoin', 'P20'), 'pwl': ('fp_pwl', 'L22-25'), 'tyn': ('tyre', 'MEDIUM'), 'tyre_age': ('tyre_age', '30'),
    'code_a': ('code_a', 'WWW'), 'code_b': ('code_b', 'WWW'), 'pst': ('pst', '22.45 s'), 'wing': ('fp_wing', 'YES'),
    'scd': ('fp_scd', '+0.512'), 'soc': ('soc_pct', '100%'), 'mix': ('mix', 'RICH'), 'ersmode': ('ers_mode', 'NONE'),
}
SIGN = {'delta': ('dl', {'g': [67, 202, 0], 'r': [225, 40, 40], 'n': None}),
        'fu': ('fu', {'g': [90, 215, 40], 'r': [235, 55, 45], 'n': None})}
TYRE = {'s': [235, 55, 45], 'm': [246, 216, 85], 'h': None, 'i': [60, 190, 60], 'w': [40, 110, 255], 'n': None}
INK = [10, 10, 12]


def picture_image(src):
    """A picture element's image (a data: URL), or None when it isn't grey (the page picture is one grey layer)."""
    import base64
    import io
    if not src or not src.startswith('data:image/') or ',' not in src:
        return None
    im = Image.open(io.BytesIO(base64.b64decode(src.split(',', 1)[1])))
    if im.mode in ('L', 'LA', '1'):
        return im
    rgb_ = im.convert('RGB')
    r, g, b = rgb_.split()
    from PIL import ImageChops
    if max(ImageChops.difference(r, g).getextrema()[1], ImageChops.difference(g, b).getextrema()[1]) > 16:
        return None
    return rgb_


def rounded_box(pic, x0, y0, x1, y1, r, v):
    """A grey box with rounded corners in the page picture: every pixel (both edges included, as ImageDraw.rectangle)
    whose centre is inside the rectangle with quarter circles of radius r at its corners. The helper's Rust build
    draws the same pixels (img.rs rounded_rect); PIL's own rounded_rectangle rasterises the corners differently."""
    r = min(r, (x1 - x0) / 2, (y1 - y0) / 2)
    if r < 1:
        ImageDraw.Draw(pic).rectangle([x0, y0, x1, y1], fill=v)
        return
    px = pic.load()
    W, H = pic.size
    for y in range(max(0, int(y0)), min(H - 1, int(y1)) + 1):  # edges cut toward zero, as PIL's rectangle
        for x in range(max(0, int(x0)), min(W - 1, int(x1)) + 1):
            fx, fy = x + 0.5, y + 0.5
            cx = x0 + r if fx < x0 + r else x1 + 1 - r if fx > x1 + 1 - r else fx
            cy = y0 + r if fy < y0 + r else y1 + 1 - r if fy > y1 + 1 - r else fy
            if (fx - cx) ** 2 + (fy - cy) ** 2 <= r * r:
                px[x, y] = v


def rgb(h):
    if not h:
        return None
    h = h.lstrip('#')
    return [int(h[i:i + 2], 16) for i in (0, 2, 4)]


def neutral(c):
    return max(c) - min(c) < 12


def value(key, leaf, sample, x, y, w, h, align, colour, style='OSD_24_bold', **extra):
    """A value placed like the editor previews it: centred in its box's height, shrunk to fit its width."""
    cap = h
    tw = text_w(sample, cap)
    if tw > w > 0:
        cap *= w / tw
        tw = w
    base = y + h / 2 + cap / 2
    px = x if align == 'left' else x + (w - tw) / 2 if align == 'centre' else x + w - tw
    if align == 'centre':
        px = x + w / 2
    v = dict(key=key, leaf=leaf, x=round(px, 1), y=round(base), align='centre' if align == 'centre' else 'left',
             cap=round(cap if style == 'OSD_80_bold' else cap / GAME_H, 1), style=style, dark=False, colour=colour)
    v.update(extra)
    return v


def convert(layout, sid, label):
    els = layout['elements']
    dst = os.path.join(ROOT, 'screens', sid)
    os.makedirs(dst, exist_ok=True)
    warn = []
    pages = {}
    alert = None
    popup = None  # 2.1.3: the editor's setting pop-up area (was always the whole screen)
    car_rect = None
    for st in PAGES:
        sc = st in SC_PAGES
        pic = Image.new('L', (1280, 720), 0)
        d = ImageDraw.Draw(pic)
        boxes, values, labels, bars = [], [], [], []
        for e in els:
            if st not in e.get('pages', PAGES):
                continue
            k = e['element']
            x, y, w, h = e['x'], e['y'], e['w'], e['h']
            rect = [x, y, x + w, y + h]
            col = rgb(e.get('colour'))
            if k in ('box', 'hline'):
                if col and neutral(col):  # into the picture (black cuts it)
                    rounded_box(pic, *rect, e.get('radius') or 0, col[0])
                elif col:
                    d.rectangle(rect, fill=0)
                    boxes.append(dict(rect=rect, colour=col, role='static'))
                continue
            if k == 'label':
                cap = h * 0.8
                tw = text_w(e.get('text', ''), cap)
                if tw > w > 0:
                    cap *= w / tw
                labels.append(dict(text=e.get('text', ''), x=x, y=round(y + h / 2 + cap / 2), cap=round(cap / GAME_H, 1),
                                   align='left', colour=col or [235, 235, 240]))
                continue
            if k == 'popup':
                popup = rect
                continue
            if k == 'alert':
                alert = rect
                continue
            if k in ('tyres', 'wears') and e.get('textOnly'):  # 2.3.11: the number in its band's colour, no cell
                sw = ('t' if k == 'tyres' else 'w') + e['corner'][-2:]
                cols = ({'b': [60, 140, 255], 'g': [67, 202, 0], 'l': [160, 225, 40], 'y': [245, 220, 40], 'a': [250, 175, 30],
                         'o': [245, 115, 30], 'r': [225, 40, 40], 'n': None} if k == 'tyres' else
                        {'g': [67, 202, 0], 'a': [245, 175, 30], 'r': [225, 40, 40], 'n': None})
                if e.get('plain'):  # its own colour
                    values.append(value(sw, ('t_' if k == 'tyres' else 'w_') + e['corner'][-2:], '108' if k == 'tyres' else '100%',
                                        x, y, w, h, 'centre', None if (not col or col == [255, 255, 255]) else col))
                    continue
                values.append(value(sw, ('t_' if k == 'tyres' else 'w_') + e['corner'][-2:], '108' if k == 'tyres' else '100%',
                                    x, y, w, h, 'centre', None, switch=sw, colours=cols))
                continue
            if k in ('tyres', 'wears'):
                d.rectangle(rect, fill=0)
                sw = ('t' if k == 'tyres' else 'w') + e['corner'][-2:]  # tfl / wfl
                role = 'tband' if k == 'tyres' else 'wband'
                b = dict(rect=rect, colour=[0, 0, 0], role=role, switch=sw)
                if e.get('radius'):
                    b['round'] = e['radius']
                boxes.append(b)
                leaf = ('t_' if k == 'tyres' else 'w_') + e['corner'][-2:]
                values.append(value(sw, leaf, '108' if k == 'tyres' else '100%', x + 8, y, w - 16, min(h * 0.55, 80),
                                    'centre', None, switch=sw, colours={'k': INK, 'n': None}))
                # the value's own box is the cell's middle band
                values[-1]['y'] = round(y + h / 2 + min(h * 0.55, 80) / 2)
                continue
            if k == 'battery':
                n = 50 if e.get('solid') else max(1, int(e.get('segments') or 20))
                gap = 0 if e.get('solid') or n == 1 else 4
                segs = []
                if e.get('vertical'):
                    sh = (h - gap * (n - 1)) / n
                    segs = [[x, round(y + h - (i + 1) * sh - i * gap), x + w, round(y + h - i * sh - i * gap)] for i in range(n)]
                else:
                    sw_ = (w - gap * (n - 1)) / n
                    segs = [[round(x + i * (sw_ + gap)), y, round(x + i * (sw_ + gap) + sw_), y + h] for i in range(n)]
                d.rectangle(rect, fill=0)
                boxes.append(dict(rect=rect, colour=rgb(e.get('track')) or [46, 57, 47], role='static'))
                lit = rgb(e.get('colour')) or [67, 202, 0]
                # 2.0.2: its overtake colour, or its own colour when it stays the same in overtake
                ot = lit if e.get('otMode') == 'none' else (rgb(e.get('otColour')) or [40, 112, 255])
                bars.append(dict(segs=segs, lit=lit, unlit=None, ot=ot, axis='v' if e.get('vertical') else 'h'))
                continue
            if k == 'fuelbar':  # the fuel gauge: segments by the tank %
                n = 50 if e.get('solid') else max(1, int(e.get('segments') or 7))
                gap = 0 if e.get('solid') or n == 1 else 4
                if e.get('vertical', True):
                    sh = (h - gap * (n - 1)) / n
                    segs = [[x, round(y + h - (i + 1) * sh - i * gap), x + w, round(y + h - i * sh - i * gap)] for i in range(n)]
                else:
                    sw_ = (w - gap * (n - 1)) / n
                    segs = [[round(x + i * (sw_ + gap)), y, round(x + i * (sw_ + gap) + sw_), y + h] for i in range(n)]
                d.rectangle(rect, fill=0)
                boxes.append(dict(rect=rect, colour=rgb(e.get('track')) or [46, 57, 47], role='static'))
                bars.append(dict(segs=segs, lit=rgb(e.get('colour')) or [245, 220, 40], unlit=None, kind='fuel',
                                 axis='v' if e.get('vertical', True) else 'h'))
                continue
            if k == 'ers':  # deploy / harvest: the track, the deploy half lit while deploying, harvest while harvesting
                d.rectangle(rect, fill=0)
                boxes.append(dict(rect=rect, colour=rgb(e.get('track')) or [36, 36, 36], role='static'))
                # 2.3.11: its own colours, and one box for both (blue deploying, red harvesting) as an option
                dc, hc = rgb(e.get('colour')) or [99, 224, 240], rgb(e.get('harvestColour')) or [166, 43, 64]
                if e.get('oneBox'):
                    boxes.append(dict(rect=rect, colour=dc, role='kdep'))
                    boxes.append(dict(rect=rect, colour=hc, role='khar'))
                elif h >= w:
                    boxes.append(dict(rect=[x, y, x + w, y + h // 2], colour=dc, role='kdep'))
                    boxes.append(dict(rect=[x, y + h // 2, x + w, y + h], colour=hc, role='khar'))
                else:
                    boxes.append(dict(rect=[x + w // 2, y, x + w, y + h], colour=dc, role='kdep'))
                    boxes.append(dict(rect=[x, y, x + w // 2, y + h], colour=hc, role='khar'))
                continue
            if k == 'deploy':  # 2.2.10: the deployment left this lap: its track, the bar over it (the game's ers_deploy_left)
                d.rectangle(rect, fill=0)
                boxes.append(dict(rect=rect, colour=rgb(e.get('track')) or [22, 69, 0], role='static'))
                boxes.append(dict(rect=rect, colour=rgb(e.get('colour')) or [67, 202, 0], role='deploy'))
                continue
            cell = None  # the coloured cells: the box's role, its number's leaf and widest text
            if k == 'straight':
                d.rectangle(rect, fill=0)
                boxes.append(dict(rect=rect, colour=col or [255, 255, 255], active=[180, 71, 223], role='mode'))
                labels.append(dict(text='STRAIGHT', x=x + w / 2, y=round(y + h / 2 + min(h * 0.55, 80) / 2),
                                   cap=round(min(h * 0.55, 80, (w - 16) / text_w('STRAIGHT', 1)) / GAME_H, 1),
                                   align='centre', colour='ink'))
                continue
            if k == 'pedals':  # 2.3.11: the throttle / brake light: its off colour, green on throttle, red on brake
                d.rectangle(rect, fill=0)
                b = dict(rect=rect, colour=rgb(e.get('colour')) or [67, 202, 0], role='pedal',
                         off=rgb(e.get('track')) or [30, 30, 34], brake=rgb(e.get('brakeColour')) or [225, 40, 40])
                if e.get('radius'):
                    b['round'] = e['radius']
                boxes.append(b)
                continue
            if k == 'overtake':
                d.rectangle(rect, fill=0)
                b = dict(rect=rect, colour=rgb(e.get('colour')) or [38, 43, 54], role='ot',
                         off=rgb(e.get('colour')) or [38, 43, 54], avail=rgb(e.get('availColour')) or [22, 63, 143],
                         on=rgb(e.get('onColour')) or [40, 112, 255])
                if e.get('radius'):
                    b['round'] = e['radius']
                boxes.append(b)
                cap = min(h * 0.55, 80, (w - 16) / text_w('OVERTAKE', 1))
                labels.append(dict(text='OVERTAKE', x=x + w / 2, y=round(y + h / 2 + cap / 2), cap=round(cap / GAME_H, 1),
                                   align='centre', colour=[255, 255, 255]))
                continue
            if k == 'lastsec':
                cell = (dict(role='lastsec', colour=[180, 71, 223]), 'fp_sec', 'S3')
            elif k == 'deltabox':
                cell = (dict(role='delta', colour=[67, 202, 0]), 'fp_delta', '-0.213')
            elif k == 'fuelbox':  # 2.3.11
                cell = (dict(role='fuel', colour=rgb(e.get('colour')) or [67, 202, 0]), 'fuel', '+0.42')
            elif k == 'sectors':
                n = e['corner'][-1]
                cell = (dict(role=f'sector{n}', colour=[180, 71, 223]), f's{n}', '1:23.456')
            elif k == 'scstatus':
                if not sc:
                    continue  # black away from a safety car (the page's own background)
                cell = (dict(role='static', colour=[255, 230, 0]), 'fp_scshort', 'VSC')
            if cell:
                d.rectangle(rect, fill=0)
                b = dict(rect=rect, **cell[0])
                if e.get('radius'):
                    b['round'] = e['radius']
                boxes.append(b)
                cap = min(h * 0.55, 80)
                v = value(k, cell[1], cell[2], x + 8, y, w - 16, cap, 'centre', None)
                v['y'] = round(y + h / 2 + v['cap'] * GAME_H / 2)
                v['dark'] = True
                values.append(v)
                continue
            if k in LEAF:
                leaf, sample = LEAF[k]
                style = 'OSD_80_bold' if k == 'gear' else 'OSD_24_bold'
                extra = {}
                c = None if (not col or col == [255, 255, 255]) else col
                dark = col is not None and max(col) < 40  # black text (on a yellow SC box): no green / red
                plain = bool(e.get('plain'))  # 2.3.11: its own colour only (no sign / compound colours)
                if k in SIGN and not dark and not plain:
                    extra = dict(switch=SIGN[k][0], colours=SIGN[k][1])
                    c = None
                if k == 'tyn' and not plain:
                    extra = dict(switch='ty', colours=TYRE)
                    c = None
                if k == 'soc' and e.get('otBlue'):  # 2.0.2: blue in overtake (the plugin's tp<page>_otv_<b|n>)
                    extra = dict(switch='otv', colours={'b': [79, 155, 255], 'n': c})
                    c = None
                values.append(value(k, leaf, sample, x, y, w, h, e.get('align') or 'right', c, style, **extra))
                if k in SIGN and dark:
                    values[-1].update(colour=None, dark=True)
                continue
            if k == 'picture':
                # 2.0.3: a grey picture (lines, outlines) is painted into the page picture; a coloured one isn't built yet
                im = picture_image(e.get('src'))
                if im is None:
                    warn.append('pictures: only grey ones (lines, outlines) are built yet; a coloured one is left out')
                    continue
                g = im.convert('L').resize((max(1, w), max(1, h)), Image.LANCZOS)
                region = pic.crop((x, y, x + w, y + h))
                pic.paste(Image.composite(g, region, g.point(lambda v: 255 if v > 8 else 0)), (x, y))
                continue
            if k == 'car':  # 2.0.3: the car damage drawing's spot (one per screen; the game shows it on the Car pages)
                car_rect = car_rect or rect
                continue
            warn.append(f'{k}: not in the build yet, left out')
        pic.save(os.path.join(dst, f'{st}_pic.png'))
        pages[st] = dict(bg=[0, 0, 0], pic=f'{st}_pic.png', ink=None, boxes=boxes, bars=bars, values=values, labels=labels)
    al = alert or [140, 160, 1140, 560]
    aw, ah = al[2] - al[0], al[3] - al[1]
    cx = (al[0] + al[2]) / 2
    big = round(min(71, ah * 0.2, aw / 12), 1)
    spec = dict(
        id=sid, label=label, release=True, format=2, sc_bar=False, labels_as_pictures=True, ink=INK,
        car=car_rect or [1270, 710, 1280, 720],  # the car damage drawing's spot (a speck off the side with none)
        popup=popup or [0, 0, 1280, 720], popup_colours={'blue': [17, 0, 255], 'red': [215, 0, 0]}, popup_tones=['light'],
        popup_text={'title': {'x': 640, 'y': 300, 'cap': 71}, 'value': {'x': 640, 'y': 480, 'cap': 71}},
        alert=al, flag_area=al,
        alert_colours={'blue': [17, 0, 255], 'amber': [255, 219, 47], 'red': [215, 0, 0], 'white': [240, 240, 244],
                       'green': [67, 202, 0]},
        alert_text={'l1': {'x': cx, 'y': round(al[1] + ah * 0.42), 'cap': big, 'y_small': round(al[1] + ah * 0.42),
                           'cap_small': round(big * 0.65, 1)},
                    'l2': {'x': cx, 'y': round(al[1] + ah * 0.78), 'cap': big, 'y_small': round(al[1] + ah * 0.7),
                           'cap_small': round(big * 0.65, 1)},
                    'one': {'x': cx, 'y': round(al[1] + ah * 0.6), 'cap': round(big * 0.85, 1)}},
        pages=pages)
    json.dump(spec, open(os.path.join(dst, 'screen.json'), 'w', encoding='utf-8'), indent=1)
    for wmsg in sorted(set(warn)):
        print('note:', wmsg)
    print({st: (len(p['values']), len(p['labels']), len(p['boxes']), len(p['bars'])) for st, p in pages.items()})


if __name__ == '__main__':
    lay = json.load(open(sys.argv[1], encoding='utf-8'))
    assert lay.get('format') == 'dd-layout-1', 'not a Dash Editor layout'
    convert(lay, sys.argv[2], sys.argv[3])
