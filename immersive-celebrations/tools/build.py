# Builds the pit wall celebration resources from the game's own pitstop.erp:
#   erp/<variant>/pitwallpeople.scene.{0,1} and pitwallpeople01/02.sequence.{0,1} (raw fragments: BXML + TSMD)
#   erp/ops.json (replace-resource ops, one set per setting combination, picked with "when")
#
# The game's PitwallPeopleSystem spawns PitwallPeopleScene (4 actors; this build drops Actor4) at the winning team's PitWallCharacter
# placement and plays PitwallPeopleIdle, then PitwallPeopleCheer. This adds copies of the 4 actors, reusing the 4
# cheer clips, each moved with a NeSequenceMovementPacket (groups in the fence gaps, groups lifted over the fence panels with a group under each, and a back layer) and started a few frames later so they don't move in step.
#
# Usage: python tools/build.py      (F1_25 = the game folder if it is not E:\Steam\steamapps\common\F1 25)
import json, math, os, shutil, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, '..', 'immersive-trophies', 'tools'))
import bxml, erp  # noqa: E402
sys.path.insert(0, os.path.join(ROOT, '..', 'driver-display', 'tools'))
import pkgfmt  # noqa: E402

# Pit wall steps (1.0.9). The game stands each team's celebration on the team's pit board holder spot
# (TimingBoardPlacementLeft/Right in <track>-animatedcharacters_pitboard.layer, <track>_common.erp), found with the
# 1.0.7 trace. At tracks with pit wall steps (pit_platform_a) those spots sit on the step tops, so the whole crowd
# stood a step's height above the walkway. Every board spot with a step under it (within STEP_NEAR metres) is lowered
# by its height above the team's crew spot (PitWallCharacter, at walkway level), when that is over MIN_DROP. Imola
# 0.5 m was confirmed in game with 1.0.8: crowd level with the marshals, board holders still fine.
# Each layer is patched in place (same size, only those positions change) and replaced whole: the launcher's
# patch-pkg set-value grows these layers and did not reach the game in the 1.0.3/1.0.4 tests.
TRACKS_DIR = '2025_asset_groups/environment_package/tracks/'
STEP_NEAR = 1.2
MIN_DROP = 0.05


class _Fmt(dict):
    def __missing__(self, k):
        return {'mat4': '<16f'}.get(k, '<16s')


pkgfmt.FMT = _Fmt(pkgfmt.FMT)


def _layers(path, want):
    """WOInstances layers of one archive whose names end in one of want: {suffix: (resource name, fragment 0)}."""
    f = open(path, 'rb').read()
    out = {}
    for n, t, fr in erp.entries(f):
        if t == 'WOInstances':
            for w in want:
                if n.endswith(w):
                    out[w] = (n, erp.fragment(f, fr[0]))
    return out


def _placed(frag, test):
    """(name, matrix) of every instance in a layer whose name passes test."""
    res = []
    for inst in pkgfmt.read(frag).get('instances') or []:
        name = inst.get('name').v
        ov = inst.get('overrides')
        if test(name) and isinstance(ov, pkgfmt.D) and ov.get('WorldObject') is not None:
            res.append((name, list(ov.get('WorldObject').get('transform').v)))
    return res


def step_track(track):
    """For one track: (erp, board layer resource, new bytes, [(board, drop)]) or None when nothing needs moving."""
    base = os.path.join(GAME, TRACKS_DIR, track, 'wep')
    common = os.path.join(base, track + '_common.erp')
    if not os.path.isfile(common):
        return None
    got = _layers(common, ('-animatedcharacters_pitboard.layer', '-dressing.layer'))
    if '-animatedcharacters_pitboard.layer' not in got or '-dressing.layer' not in got:
        return None
    steps = [m for _n, m in _placed(got['-dressing.layer'][1], lambda n: 'pit_platform_a' in n)]
    if not steps:
        return None
    spots = []
    for e in sorted(os.listdir(base)):
        if e.endswith('.erp') and e != track + '_common.erp':
            lay = _layers(os.path.join(base, e), ('-animatedcharacters.layer',))
            if lay:
                spots = [m for _n, m in _placed(lay['-animatedcharacters.layer'][1], lambda n: 'PitWallCharacter' in n)]
                if spots:
                    break
    if not spots:
        return None
    res, old = got['-animatedcharacters_pitboard.layer']
    new = bytearray(old)
    moved = []
    for name, m in _placed(old, lambda n: 'timingboardplacement' in n.lower()):
        pos = m[12:15]
        step = min(steps, key=lambda q: math.hypot(q[12] - pos[0], q[14] - pos[2]))
        if math.hypot(step[12] - pos[0], step[14] - pos[2]) > STEP_NEAR:
            continue
        spot = min(spots, key=lambda q: math.dist(q[12:15], pos))
        drop = pos[1] - spot[13]
        if drop <= MIN_DROP:
            continue
        raw = struct.pack('<16f', *m)
        at = old.find(raw)
        assert at >= 0 and old.find(raw, at + 1) < 0, (track, name)
        for i in range(3):
            m[12 + i] -= drop * m[4 + i]
        new[at:at + 64] = struct.pack('<16f', *m)
        moved.append((name.split('$')[-1], round(drop, 3)))
    assert len(new) == len(old)
    if not moved:
        return None
    return TRACKS_DIR + track + '/wep/' + track + '_common.erp', res, bytes(new), moved


def step_ops(out):
    ops, report = [], {}
    os.makedirs(os.path.join(out, 'steps'), exist_ok=True)
    for track in sorted(os.listdir(os.path.join(GAME, TRACKS_DIR))):
        r = step_track(track)
        if not r:
            continue
        erp_rel, res, data, moved = r
        src = f'erp/steps/{track}-pitboard.layer.0'
        open(os.path.join(ROOT, src), 'wb').write(data)
        ops.append({'op': 'replace-resource', 'erp': erp_rel, 'resource': res, 'fragment': 0, 'source': src})
        report[track] = [len(moved), min(d for _n, d in moved), max(d for _n, d in moved)]
    return ops, report


GAME = os.environ.get('F1_25', r'E:\Steam\steamapps\common\F1 25')
ERP_REL = '2025_asset_groups/animation_package/scenes/pitstops/pitstop.erp'
SCENE = 'eaid://animation_package/scenes/pitwallpeople/pitwallpeople.scene'
IDLE = 'eaid://animation_package/sequences/pitwall/pitwallpeople01.sequence'
CHEER = 'eaid://animation_package/sequences/pitwall/pitwallpeople02.sequence'

# Scene axes (seen in game, 0.1.0 test at Bahrain): Z runs along the wall, +X towards the track, Y up.
# Layout (0.1.1 test at Bahrain, 2 m spacing): the stock 4 stand in a fence gap; gaps are 4 m apart and the fence top is
# about 2 m above the wall top. Gap groups lean over the wall like the stock 4; panel groups (halfway between gaps) are
# lifted so their arms rest on the fence top. The back layer stands behind and above each group, for a bunched crowd.
GAP = 4.0                         # metres between fence gaps (Bahrain; settings 3/4/5 in 0.1.2-0.1.4, 4 confirmed)
CLIMB = 2.0                       # panel groups' lift (m; 2.0 confirmed in 0.1.2)
GAP_GROUPS = [-1, 1]              # extra gap groups, in gap steps (the stock 4 are at 0)
PANEL_GROUPS = [-0.5, 0.5]        # panel groups, in gap steps
BACK = (-0.6, 0.35, 0.35)         # back layer offset from its front group: x (towards the pit lane), y, z
UNDER_X = -0.35                   # under groups: behind each panel at wall height, back far enough that arms meet the mesh
# Whole crowd shift, stock 4 included (0.1.2 test: the back layer's +Z showed camera-left from the track, so
# camera-right is -Z). Values are in gap steps.
SHIFTS = {'left': 1, 'none': 0, 'right': -1}
# Clip 4 stands about a step back from the wall and can't be seen from the track (0.1.5 identify test), so every group
# is clips 1-3 and the stock Actor4 is taken out of the scene too.
CLIPS = (1, 2, 3)
DROP_STOCK = b'Actor4'
# With the back layer each panel has three groups along the fence top and three along the bottom (0.1.6 test, the
# user's marked screenshot: fill the space between the two top groups and either side of the bottom group).
PANEL_ROW = (-1.0, 0.0, 1.0)      # group positions along a panel, m from its middle
DELAYS = [3, 7, 11, 5, 9, 13, 2, 6, 10, 4, 8, 12, 14, 1, 15, 6, 3, 9, 12, 5, 16, 0, 7, 11, 4, 13, 2, 9, 14, 6, 10, 1, 8, 15, 5, 12]   # cheer start delay per copy (frames)


# While the game runs, the launcher has its built pitstop.erp in the game folder, so read the stock one by hash:
# the game file if it matches, else the launcher's baseline copy (E:\Games\Swofty\baseline\objects).
STOCK_SHA = '7d5b4d960419b3e03466401002de37ff22b9c5d2593848d17b4b10e38e15b8bc'
BASELINE = os.environ.get('SWOFTY_BASELINE', r'E:\Games\Swofty\baseline\objects')


def stock_bytes():
    import hashlib
    for path in (os.path.join(GAME, ERP_REL), os.path.join(BASELINE, STOCK_SHA[:2], STOCK_SHA)):
        if os.path.isfile(path):
            data = open(path, 'rb').read()
            if hashlib.sha256(data).hexdigest() == STOCK_SHA:
                return data
    sys.exit('stock pitstop.erp not found (game file is modded and no baseline copy); update STOCK_SHA after a game update')


def stock():
    f = stock_bytes()
    out = {}
    for name, _t, frags in erp.entries(f):
        if name in (SCENE, IDLE, CHEER):
            out[name] = [erp.fragment(f, fr) for fr in frags]
    assert len(out) == 3, 'pitstop.erp is missing a pit wall resource'
    return out


def el(name, attrs, kids=()):
    return [name, [(k, v) for k, v in attrs], list(kids), 0, 0]


def fmt(v):
    return b'%.6f' % v


def movement(layer, x, y, z):
    return el(b'NeSequencePacket', [(b'name', layer), (b'type', b'NeSequenceMovementPacket')], [
        el(b'Key', [(b'time_f', b'0'), (b'X', fmt(x)), (b'Y', fmt(y)), (b'Z', fmt(z))]),
        el(b'Key', [(b'time_f', b'0'), (b'weight', b'1.000000')]),
    ])


def copies(gap, climb, back, shift=0, climbers=True, first=4):
    """(new actor id, stock actor 1-3, offset xyz, delay) for every added actor."""
    gaps = [(0.0, 0.0, g * gap) for g in GAP_GROUPS]
    rows = list(gaps)
    row = PANEL_ROW if back else (0.0,)
    if back:
        # gap groups get a back layer; the raised crew spread side by side along the fence top instead (0.1.3 test:
        # a raised back layer floated in mid air)
        bx, by, bz = BACK
        rows += [(x + bx, y + by, z + bz) for x, y, z in [(0.0, 0.0, 0.0)] + gaps]
    if climbers:
        rows += [(0.0, climb, g * gap + sp) for g in PANEL_GROUPS for sp in row]
    rows += [(UNDER_X, 0.0, g * gap + sp) for g in PANEL_GROUPS for sp in row]
    out = []
    for x, y, z in rows:
        for a in CLIPS:
            n = len(out)
            out.append((b'Actor%d' % (first + n), a, (x, y, z + shift * gap), DELAYS[n % len(DELAYS)]))
    return out


def build_scene(frags, extra, drop=True):
    root, tail = bxml.parse(frags[0])
    scene = root[2][0]
    by_id = {bxml.attr(m, b'new_id'): m for m in scene[2]}
    if drop:
        scene[2] = [m for m in scene[2] if bxml.attr(m, b'new_id') != DROP_STOCK]
    for new_id, a, _off, _d in extra:
        m = bxml.clone(by_id[b'Actor%d' % a])
        bxml.set_attr(m, b'new_id', new_id)
        scene[2].append(m)
    return root, tail


def shift_keys(packet, d):
    for k in packet[2]:
        if k[0] in (b'AnimKey', b'WeightKey'):
            bxml.set_attr(k, b'time_f', b'%d' % (int(bxml.attr(k, b'time_f')) + d))


def build_seq(frags, extra, cheer, offset_cheer, stock_off=None, drop=True):
    root, tail = bxml.parse(frags[0])
    by_name = {bxml.attr(c, b'name'): c for c in root[2]}
    if drop:
        root[2] = [c for c in root[2] if bxml.attr(c, b'name') != DROP_STOCK]
    if stock_off and (offset_cheer or not cheer):   # move the stock 4 with the crowd
        for c in list(root[2]):
            c[2].append(movement(bxml.attr(c[2][0], b'name'), *stock_off))
    for new_id, a, off, d in extra:
        c = bxml.clone(by_name[b'Actor%d' % a])
        bxml.set_attr(c, b'name', new_id)
        anim = c[2][0]
        layer = bxml.attr(anim, b'name')
        if cheer:
            shift_keys(anim, d)
            if offset_cheer:
                c[2].append(movement(layer, *off))
        else:
            c[2].append(movement(layer, *off))
        root[2].append(c)
    return root, tail


def write(dirpath, name, root, tail, stock_frags):
    data = bxml.write(root, tail)
    bxml.parse(data)  # must read back
    head = bxml.tsmd(root, stock_frags[0], stock_frags[1])
    os.makedirs(dirpath, exist_ok=True)
    open(os.path.join(dirpath, name + '.0'), 'wb').write(data)
    open(os.path.join(dirpath, name + '.1'), 'wb').write(head)


def main():
    s = stock()
    out = os.path.join(ROOT, 'erp')
    if os.path.isdir(out):
        shutil.rmtree(out)
    ops = []

    def op(resource, src, when):
        for i in (0, 1):
            ops.append({'op': 'replace-resource', 'erp': ERP_REL, 'resource': resource, 'fragment': i,
                        'source': f'erp/{src}.{i}', 'when': when})

    # 1.0: the layout the tests settled on is fixed (crowd one gap right, back layer on, cheer offset on idle and
    # cheer); only the crew climbing the fence can be switched off.
    shift = SHIFTS['right']
    stock_off = (0.0, 0.0, shift * GAP)

    def variant(r, w, extra_scene, extra_seq, off, drop):
        root, tail = build_scene(s[SCENE], extra_scene, drop)
        write(os.path.join(out, r), 'pitwallpeople.scene', root, tail, s[SCENE])
        op(SCENE, f'{r}/pitwallpeople.scene', w)
        root, tail = build_seq(s[IDLE], extra_seq, False, False, off, drop)
        write(os.path.join(out, r), 'pitwallpeople01.sequence', root, tail, s[IDLE])
        op(IDLE, f'{r}/pitwallpeople01.sequence', w)
        root, tail = build_seq(s[CHEER], extra_seq, True, True, off, drop)
        write(os.path.join(out, r), 'pitwallpeople02.sequence', root, tail, s[CHEER])
        op(CHEER, f'{r}/pitwallpeople02.sequence', w)

    # 1.0.9: the climbers are gone (each track's fence has its own height, so they float at most tracks):
    # one crowd at ground level, 36 crew.
    variant('ground', None, copies(GAP, CLIMB, True, 0, False), copies(GAP, CLIMB, True, shift, False), stock_off, True)
    for o in ops:
        o.pop('when', None)
    steps, report = step_ops(out)
    ops += steps
    json.dump({'schema_version': 1, 'ops': ops}, open(os.path.join(out, 'ops.json'), 'w'), indent=1)
    print(json.dumps({'ok': True, 'ops': len(ops), 'actors': 3 + len(copies(GAP, CLIMB, True, 0, False)),
                      'step_tracks': report}))


if __name__ == '__main__':
    main()
