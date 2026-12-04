"""2.1.3: the pop-up and alert texts sized from their boxes (no hand-set sizes): every screen, built-in or made in the
Dash Editor, gets text that fits its box. The same rule is in helper/src/popfit.rs (custom screens) and the editor's
preview (dash-editor.html popFit); keep the three alike.

The plugin picks a size per text by its length (driver_display.cpp): a pop-up title is big up to 8 letters, a value up
to 6; an alert's two lines are big up to 7 letters a line. Each size is fitted to the longest text it can get:"""

MAX_CAP = 71.0      # the game won't build text past scale 1.9 (cap 71)
CHAR_W = 1.1        # a letter's width in caps (the game font's capitals average 1.07)
STEPS = {
    'title': (8, 11),   # big: FUEL MIX, DIFF; small: LAP INVALID, BRAKE BIAS
    'value': (6, 13),   # big: 56.0, 100%, LEAN; small: the lap-invalid reasons (short_reason: 13 letters at most)
    'line': (7, 13),    # big: RETIRED / NOR; small: half of the longest alerts (SLOW PUNCTURE)
}
LINE_H = 0.36       # two lines: each at most this share of the box height
ONE_H = 0.5         # one line: at most half its box's height


def _pad(w):
    return max(10.0, 0.05 * w)


def _cap(w, h_limit, chars):
    return round(max(4.0, min(MAX_CAP, h_limit, (w - 2 * _pad(w)) / (chars * CHAR_W))), 1)


def _line(x, centre, w, h_limit, kind, keep=None):
    big_n, small_n = STEPS[kind]
    big = _cap(w, h_limit, big_n)
    small = min(big, _cap(w, h_limit, small_n))
    out = dict(x=round(x, 1), y=round(centre + big * 0.55), cap=big, y_small=round(centre + small * 0.55),
               cap_small=small)
    if keep and keep.get('colour'):
        out['colour'] = keep['colour']
    return out


def _two(y0, y1, cap1, cap2):
    """Two lines' centres: close together in the middle of a big box, spread in a small one."""
    mid, h = (y0 + y1) / 2, y1 - y0
    off = min(h * 0.19, 0.62 * (cap1 + cap2))
    return mid - off, mid + off


def fit(spec):
    """The spec with popup_text / alert_text worked out from popup / alert (and popup_back); colours kept."""
    s = dict(spec)
    if s.get('popup'):
        x0, y0, x1, y1 = s['popup']
        w, h = x1 - x0, y1 - y0
        old = s.get('popup_text') or {}
        back = (s.get('popup_back') or {}).get('rect')
        if back and back[2] - x1 > 40:  # the value beside the box (the Red Bull's): one line each
            vx0, vx1 = x1, back[2]
            s['popup_text'] = {
                'title': _line((x0 + x1) / 2, (y0 + y1) / 2, w, h * ONE_H, 'title', old.get('title')),
                'value': _line((vx0 + vx1) / 2, (back[1] + back[3]) / 2, vx1 - vx0, (back[3] - back[1]) * ONE_H, 'value',
                               old.get('value'))}
        else:  # title over value
            c1, c2 = _two(y0, y1, _cap(w, h * LINE_H, STEPS['title'][0]), _cap(w, h * LINE_H, STEPS['value'][0]))
            s['popup_text'] = {
                'title': _line((x0 + x1) / 2, c1, w, h * LINE_H, 'title', old.get('title')),
                'value': _line((x0 + x1) / 2, c2, w, h * LINE_H, 'value', old.get('value'))}
    if s.get('alert'):
        x0, y0, x1, y1 = s['alert']
        w, h = x1 - x0, y1 - y0
        cx = (x0 + x1) / 2
        one = _line(cx, (y0 + y1) / 2, w, h * ONE_H, 'line')
        big = _cap(w, h * LINE_H, STEPS['line'][0])
        c1, c2 = _two(y0, y1, big, big)
        s['alert_text'] = {'l1': _line(cx, c1, w, h * LINE_H, 'line'),
                           'l2': _line(cx, c2, w, h * LINE_H, 'line'),
                           'one': dict(x=one['x'], y=one['y_small'], cap=one['cap_small'])}
    return s


# 2.1.4: the full screens (flags, penalties, OVERTAKE ENABLED, ...) in a screen's flag area: title and subtitle sized
# from the area's width, as the pop-ups are (before, both shrank with the area's height: the Red Bull's subtitle came
# out unreadable). The full screen's own sizes are the most (title scale 1.9 = cap 71, subtitle 0.95 = cap 35.5).
FULL_TITLE = 15     # STOP-GO PENALTY, +10 SEC PENALTY, STUCK WHEEL NUT
FULL_SUB = 28       # APPROACHING DISQUALIFICATION (OVERTAKE's DISABLED: TOO EARLY is 19)
FULL_SUB_MAX = 35.5


def full(fa):
    """(title, subtitle) scale factors (1 = the full screen's sizes) for a flag area in canvas units (1670 x 942)."""
    w, h = fa[2] - fa[0], fa[3] - fa[1]
    room = w - 2 * _pad(w)
    t = min(MAX_CAP, room / (FULL_TITLE * CHAR_W), 0.3 * h)
    s = min(FULL_SUB_MAX, room / (FULL_SUB * CHAR_W), 0.15 * h)
    return round(t / MAX_CAP, 3), round(s / FULL_SUB_MAX, 3)


def smallest(spec):
    """The smallest text size the pop-ups get (the Dash Editor warns under 20)."""
    s = fit(spec)
    caps = [p['cap_small'] for k in ('popup_text', 'alert_text') for n, p in (s.get(k) or {}).items() if n != 'one']
    return min(caps) if caps else MAX_CAP
