# Builds the pit wall celebration resources from the game's own pitstop.erp:
#   erp/<variant>/pitwallpeople.scene.{0,1} and pitwallpeople01/02.sequence.{0,1} (raw fragments: BXML + TSMD)
#   erp/ops.json (replace-resource ops, one set per setting combination, picked with "when")
#
# The game's PitwallPeopleSystem spawns PitwallPeopleScene (4 actors; this build drops Actor4) at the winning team's PitWallCharacter
# placement and plays PitwallPeopleIdle, then PitwallPeopleCheer. This adds copies of the 4 actors, reusing the 4
# cheer clips, each moved with a NeSequenceMovementPacket (groups in the fence gaps, groups lifted over the fence panels with a group under each, and a back layer) and started a few frames later so they don't move in step.
#
# Usage: python tools/build.py      (F1_25 = the game folder if it is not E:\Steam\steamapps\common\F1 25)
import json, os, shutil, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, '..', 'immersive-trophies', 'tools'))
import bxml, erp  # noqa: E402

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


def stock():
    f = open(os.path.join(GAME, ERP_REL), 'rb').read()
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


def copies(gap, climb, back, shift=0, climbers=True):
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
            out.append((b'Actor%d' % (4 + n), a, (x, y, z + shift * gap), DELAYS[n % len(DELAYS)]))
    return out


def build_scene(frags, extra):
    root, tail = bxml.parse(frags[0])
    scene = root[2][0]
    by_id = {bxml.attr(m, b'new_id'): m for m in scene[2]}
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


def build_seq(frags, extra, cheer, offset_cheer, stock_off=None):
    root, tail = bxml.parse(frags[0])
    by_name = {bxml.attr(c, b'name'): c for c in root[2]}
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
    for climbers in (True, False):
        r = 'climb' if climbers else 'ground'
        w = {'climbers': climbers}
        root, tail = build_scene(s[SCENE], copies(GAP, CLIMB, True, 0, climbers))
        write(os.path.join(out, r), 'pitwallpeople.scene', root, tail, s[SCENE])
        op(SCENE, f'{r}/pitwallpeople.scene', w)
        extra = copies(GAP, CLIMB, True, shift, climbers)
        root, tail = build_seq(s[IDLE], extra, False, False, stock_off)
        write(os.path.join(out, r), 'pitwallpeople01.sequence', root, tail, s[IDLE])
        op(IDLE, f'{r}/pitwallpeople01.sequence', w)
        root, tail = build_seq(s[CHEER], extra, True, True, stock_off)
        write(os.path.join(out, r), 'pitwallpeople02.sequence', root, tail, s[CHEER])
        op(CHEER, f'{r}/pitwallpeople02.sequence', w)
    json.dump({'schema_version': 1, 'ops': ops}, open(os.path.join(out, 'ops.json'), 'w'), indent=1)
    print(json.dumps({'ok': True, 'ops': len(ops), 'actors': 3 + len(copies(GAP, CLIMB, True)),
                      'actors_ground': 3 + len(copies(GAP, CLIMB, True, 0, False))}))


if __name__ == '__main__':
    main()
