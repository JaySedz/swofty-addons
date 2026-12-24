import json
# Builds the dash's UI files from the game's own stock files:
#   ui/lcd_display.idf    the wheel LCD layout (UILayout)
#   ui/race_assets_f1.ui  the race HUD template that feeds it (UIDF)
# and erp/driver_display.json, the launcher ops that swap them into the game's packages.
#
# Usage: python tools/build_ui.py ["<F1 25 install folder>"]
# Reads the untouched originals from <install>/Original_GameData, falling back to the live packages.
import copy, json, math, os, random, struct, sys, uuid

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import erp
import pkgfmt
import pop_fit
import texture
from pkgfmt import D, L, V

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAME = sys.argv[1] if len(sys.argv) > 1 else r'E:\Steam\steamapps\common\F1 25'
# 2.0.0: one screen a build (tools/build_all.py builds every screen in screens/ and joins their ops)
SCREEN = os.environ.get('DD_SCREEN', 'ferrari')
OUTP = f'ui/{SCREEN}'
PKGS = ['2025_asset_groups/ui_package/flow_race_assets_f1.erp', '2025_asset_groups/ui_package/flow_options.erp']
LCD = 'eaid://ui_package/art/osd/components/steering_lcd_display/lcd_display.idf'
TPL = 'eaid://ui_package/templates/race_assets_f1.ui'
rng = random.Random(0x5ED2)  # stable ids from build to build
SHOW_LEAF = '#ui_menu_data.hud_rdash_show'  # true while the dash is up (set by the plugin)


TP_SHARED = []  # 2.2.8: the shared switch copies [pages, switch, colour] (tp_shared.json)

def djb2(s):
    h = 5381
    for c in s.encode():
        h = (h * 33 + c) & 0xffffffff
    return h


MODDED = (b'rd_backdrop', b'rdash_', b'wd_popup', b'wd_rpm')  # a dash addon's elements: not the game's own file


def stock(resource, rtype):
    """The game's current file. The live package comes first: the launcher's Original_GameData backup can predate
    game patches (its race template was the release one, without the June patch's overtake tooltip entries). A live
    package a dash addon has written into is skipped. A clean live file is kept in build/stock (ignored by git:
    game files stay out of the repository), and that copy is used while the live package holds a dash addon's
    elements, before falling back to Original_GameData."""
    short = resource.rsplit("/", 1)[-1]
    cache = os.path.join(ROOT, 'build', 'stock', short)
    for base in (GAME, 'cache', os.path.join(GAME, 'Original_GameData')):
        if base == 'cache':
            if os.path.exists(cache):
                print(f'{short} from {cache} (the clean live copy)')
                return open(cache, 'rb').read()
            continue
        path = os.path.join(base, PKGS[0])
        if not os.path.exists(path):
            continue
        f = open(path, 'rb').read()
        for name, t, frags in erp.entries(f):
            if name == resource and t == rtype:
                data = erp.fragment(f, frags[0])
                if any(m in data for m in MODDED):
                    print(f'{path}: {resource.rsplit("/", 1)[-1]} holds a dash addon\'s elements, skipped')
                    break
                print(f'{short} from {path}')
                if base == GAME:
                    os.makedirs(os.path.dirname(cache), exist_ok=True)
                    open(cache, 'wb').write(data)
                return data
    raise SystemExit(f'{resource} not found under {GAME}')


# ------------------------------------------------------------------ layout (.idf)
class Layout:
    def __init__(self, data):
        self.root = pkgfmt.read(data)
        self.scene0 = self.root.get('scenelist')[0]
        self.scene = self.scene0.get('scene')

    def nodes(self, n=None):
        n = n or self.scene
        yield n
        for c in n.get('children'):
            yield from self.nodes(c)

    def node(self, name):
        for n in self.nodes():
            if n.get('name').v == name:
                return n
        raise KeyError(name)

    @staticmethod
    def param(n, key, value=None):
        for p in n.get('params'):
            if p.get('name').v == key:
                if value is not None:
                    p.set('value', value)
                return p.get('value')
        if value is not None:
            n.get('params').append(D([('value', value), ('name', V('str', key))]))
        return value

    def hide(self, name):
        """Moves a stock element (and its children) far off the screen. Its widgets keep running harmlessly."""
        self.move(name, y=60.0)

    def move(self, name, x=None, y=None, sx=None, sy=None):
        n = self.node(name)
        p = list(n.get('position').v)
        s = list(n.get('scale').v)
        if x is not None: p[0] = x
        if y is not None: p[1] = y
        if sx is not None: s[0] = sx
        if sy is not None: s[1] = sy
        n.set('position', V('vec3', tuple(p)))
        n.set('scale', V('vec3', tuple(s)))

    def add_text(self, name, like, x, y, style=None, width=None, layer=None, keep_anim=False, halign=None):
        """A new text element cloned from an existing one. Its id is djb2(name), as the game's top-level
        nodes are, and the name hash joins the scene's sorted lookup."""
        src = self.node(like)
        n = copy.deepcopy(src)
        n.set('name', V('str', name))
        n.set('elementId', V('ui32', djb2(name)))
        n.set('children', L())
        if not keep_anim:
            n.set('anims', L())
        self.param(n, 'guid', V('str', str(uuid.UUID(int=rng.getrandbits(128), version=4))))
        if style: self.param(n, 'style', V('str', style))
        if width is not None: self.param(n, 'boxWidth', V('fp32', float(width)))
        if layer is not None: self.param(n, 'eLayer.layer', V('si32', int(layer)))
        if halign: self.param(n, 'halign', V('str', halign))
        p = list(n.get('position').v)
        p[0], p[1] = x, y
        n.set('position', V('vec3', tuple(p)))
        self._register(n)
        return n

    def _register(self, n):
        name = n.get('name').v
        if any(m.get('name').v == name for m in self.nodes()):
            raise ValueError(f'node {name} exists')
        self.scene.get('children').append(n)
        look = self.scene0.get('nodeidlookup')
        vals = sorted({x.v for x in look} | {djb2(name)})
        self.scene0.set('nodeidlookup', L(V('ui32', v) for v in vals))

    # The plain rectangle every box is drawn with: the stock ERS bar background's mesh, 5.12 x 0.30, lying in
    # the mesh's x/z plane; the node's -90 degree turn about x stands it up, so the rectangle runs from the
    # node's position right by 5.12 and up by 0.30 (the node is its bottom left corner) and the node's scale
    # x / z stretch it. Its colour comes from the node's animation clip (the animated OSD material).
    # The rectangle: the stock white divider line (static lcd_display material, 7.0 x 0.02), stretched. Its
    # colour is the colourOverride of the group widget over it. 0.0.4-0.0.11 used the ERS bar background with
    # an animation clip, but that mesh's own yellow green multiplies the clip colour (blue came out green).
    RECT_LIKE = 'divider_horizontal_4'

    def add_rect(self, name, x, y, w, h, layer=12, like=None, keep_anim=False):
        """A new rectangle with its bottom left corner at (x, y), w wide and h high, drawn with the mesh of the
        stock node `like`. Meshes lie in their x/z plane and the node's turn about x stands them up, so a mesh
        spanning x [x0, x1] and z [z0, z1] covers screen x [px + x0 sx, px + x1 sx], y [py - z1 sz, py - z0 sz]."""
        src = self.node(like or self.RECT_LIKE)
        g = src.get('geoms')[0]
        mn, mx = g.get('extentsmin').v, g.get('extentsmax').v
        n = copy.deepcopy(src)
        n.set('name', V('str', name))
        n.set('elementId', V('ui32', djb2(name)))
        n.set('children', L())
        if not keep_anim:
            n.set('anims', L())
        self.param(n, 'guid', V('str', str(uuid.UUID(int=rng.getrandbits(128), version=4))))
        self.param(n, 'eLayer.layer', V('si32', int(layer)))
        sx, sz = w / (mx[0] - mn[0]), h / (mx[2] - mn[2])
        p = list(n.get('position').v)
        p[0], p[1] = x - mn[0] * sx, y + mx[2] * sz
        n.set('position', V('vec3', tuple(p)))
        s = list(n.get('scale').v)
        s[0], s[2] = sx, sz
        n.set('scale', V('vec3', tuple(s)))
        self._register(n)
        return n

    def add_null(self, name, like='ers_null'):
        """2.1.7: an empty node (a copy of the stock eNull, no children) at the origin, a parent for nodes that
        another switch hides with it (its group's path [name], the children's [name, child])."""
        n = copy.deepcopy(self.node(like))
        n.set('name', V('str', name))
        n.set('elementId', V('ui32', djb2(name)))
        n.set('children', L())
        n.set('anims', L())
        self.param(n, 'guid', V('str', str(uuid.UUID(int=rng.getrandbits(128), version=4))))
        p = list(n.get('position').v)
        p[0] = p[1] = p[2] = 0.0
        n.set('position', V('vec3', tuple(p)))
        self._register(n)
        return n

    def reparent(self, child, parent):
        """2.1.7: moves a top-level node under parent (its position stays: the parent sits at the origin)."""
        kids = self.scene.get('children')
        i = next(k for k, x in enumerate(kids) if x.get('name').v == child)
        n = kids.pop(i)
        self.node(parent).get('children').append(n)

    def encode(self):
        return pkgfmt.assemble(self.root)


# ------------------------------------------------------------------ template (.ui)
def near_white(c):
    return min(c[:3]) >= 220


class Template:
    def __init__(self, data):
        self.root = pkgfmt.read(data)
        self.lcd = next(t for t in self.root.get('Templates') if t[0].get('name').v == 'lcd_modern')
        self.ids = set()
        self._collect(self.root)

    def _collect(self, c):
        for k, b in (c if isinstance(c, D) else enumerate(c)):
            if isinstance(b, (D, L)):
                self._collect(b)
            elif k == 'id' and b.t == 'ui32':
                self.ids.add(b.v)

    def widget(self, name):
        for w in self.lcd[1]:
            if w[0].get('name') is not None and w[0].get('name').v == name:
                return w
        raise KeyError(name)

    def bind_text(self, widget, dbentry, value=''):
        props = self.widget(widget)[0]
        props.set('text', D([('value', V('str', value)), ('dbentry', V('str', dbentry))]))

    @staticmethod
    def rgba(colour):
        """(r, g, b[, a]) as 0..1 floats or 0..255 ints -> the widget property colourOverride."""
        floats = all(isinstance(x, float) for x in colour)
        c = list(colour) + [1.0 if floats else 255] * (4 - len(colour))
        if floats:
            c = [round(x * 255) for x in c]
        return D([('value', V('rgba', tuple(int(x) for x in c)))])

    def add_label(self, name, node, dbentry, like='speedo_speed', value='', colour=None, visible=None, loc=False):
        """A label widget (UILB) that shows the text at dbentry in node; colour sets its colourOverride (the
        game's own way to colour an element, used by 313 of its templates); visible a bool leaf."""
        w = copy.deepcopy(self.widget(like))
        props = w[0]
        props.set('id', V('ui32', self._new_id()))
        props.set('name', V('str', name))
        props.set('nameId', V('ui32', djb2(name)))
        props.set('text', D([('value', V('str', value)), ('dbentry', V('str', dbentry))]
                             + ([('isloctag', V('bool', 1))] if loc else [])))  # 2.2.3: a language key, translated
        # white text needs no override (the game colours only the first ~128 widgets: see order_widgets)
        props[:] = [(k, v) for k, v in props if k != 'colourOverride']
        if colour is not None and not near_white(colour):
            props.set('colourOverride', self.rgba(colour))
        if visible is not None:
            props.set('visible', D([('value', V('bool', 0)), ('dbentry', V('str', visible))]))
        w[4] = L([L([D([('nodeId', V('ui32', djb2(node))), ('debugName', V('str', node))])])])
        self.lcd[1].append(w)
        return w

    def find_any(self, name):
        """A widget anywhere in the file (any template), by name."""
        def walk(c):
            if isinstance(c, L) and len(c) >= 5 and isinstance(c[0], D) and c[0].get('name') is not None \
                    and c[0].get('name').v == name and c[0].get('type') is not None:
                return c
            for x in (c if isinstance(c, L) else [v for _, v in c]):
                if isinstance(x, (D, L)):
                    r = walk(x)
                    if r is not None:
                        return r
            return None
        r = walk(self.root)
        if r is None:
            raise KeyError(name)
        return r

    def _new_id(self):
        nid = rng.getrandbits(32)
        while nid in self.ids:
            nid = rng.getrandbits(32)
        self.ids.add(nid)
        return nid

    def add_group(self, name, nodes, dbentry=None, negate=False, colour=None, texture=None, texture_db=None):
        """A group widget (UIGP) over nodes: shown while the bool at dbentry is true (false with negate), always
        without one, and tinted with colour (colourOverride). Shapes are the white divider mesh, so the
        override is their colour."""
        w = copy.deepcopy(self.find_any('ers_bar_deploy_used_bg'))
        props = D([('id', V('ui32', self._new_id())), ('version', V('ui32', 0)), ('type', V('ui32', 1346849109))])
        if texture is not None:  # a fixed texture for its nodes (ignored on the LCD: 0.4.10)
            props.insert(0, ('textureOverride', D([('value', V('str', texture))])))
        if texture_db is not None:  # the texture from a leaf, as the stock LCD's 2026 mod icons get theirs
            props.insert(0, ('textureOverride', D([('value', V('str', '')), ('dbentry', V('str', texture_db))])))
        if colour is not None and not near_white(colour):  # the divider mesh is white already
            props.append(('colourOverride', self.rgba(colour)))
        if dbentry is None:
            vis = [('value', V('bool', 1))]
        else:
            vis = [('value', V('bool', 0)), ('dbentry', V('str', dbentry))]
        if negate:
            vis.insert(0, ('dbentrynegate', V('bool', 1)))
        props.append(('visible', D(vis)))
        props.append(('nameId', V('ui32', djb2(name))))
        props.append(('name', V('str', name)))
        w[0] = props
        # [4] is a list of node paths (each a list from a top-level node down); one path per node here
        # 2.1.7: 'parent/child' is a path down from a top-level node
        w[4] = L([L([D([('nodeId', V('ui32', djb2(p))), ('debugName', V('str', p))]) for p in n.split('/')])
                  for n in nodes])
        self.lcd[1].append(w)
        return w

    def add_fraction(self, name, node, dbentry):
        """2.2.3: an animation widget (the stock ers_deploy's kind): plays node's animation clip to the 0..1 value
        at dbentry (the game's own, e.g. ers_deploy_left), as the stock wheel's deployment bar does."""
        w = copy.deepcopy(self.find_any('ers_deploy'))
        props = w[0]
        props.set('id', V('ui32', self._new_id()))
        props.set('nameId', V('ui32', djb2(name)))
        props.set('name', V('str', name))
        props.set('fraction', D([('value', V('fp32', 0.0)), ('dbentry', V('str', dbentry))]))
        w[4] = L([L([D([('nodeId', V('ui32', djb2(node))), ('debugName', V('str', node))])])])
        self.lcd[1].append(w)
        return w

    def encode(self):
        return pkgfmt.assemble(self.root)


def stock_frags(resource, rtype):
    for base in (os.path.join(GAME, 'Original_GameData'), GAME):
        path = os.path.join(base, PKGS[0])
        if not os.path.exists(path):
            continue
        f = open(path, 'rb').read()
        for name, t, frags in erp.entries(f):
            if name == resource and t == rtype:
                return [erp.fragment(f, fr) for fr in frags]
    raise SystemExit(f'{resource} not found under {GAME}')


def shared_stock_elements(lcd):
    """1.2.8: the game's wheel screen elements that other templates in the dash's archives lay out too. The F1 / F2
    HUD dials of flow_options.erp's hud_dynamic_templates.ui name nodes of the wheel screen (mod_1..mod_4,
    ers_null, ignore_null), and launcher 1.10.23 refuses a build whose archive loses a node a stock layout step
    names ("layout step ... was in the stock scenes of this archive and is in no edited scene's nodeidlookup"; a
    player's report: the game didn't start). Read from the game's own templates, so a game patch is followed."""
    top = list(lcd.scene.get('children'))
    owner = {}
    for k in top:
        for n in lcd.nodes(k):
            owner[djb2(n.get('name').v)] = k.get('name').v
    keep = set()

    def walk(x):
        if isinstance(x, D):
            nid = x.get('nodeId')
            if nid is not None and getattr(nid, 't', None) == 'ui32' and nid.v in owner:
                keep.add(owner[nid.v])
            for _, v in x:
                if isinstance(v, (D, L)):
                    walk(v)
        elif isinstance(x, L):
            for v in x:
                if isinstance(v, (D, L)):
                    walk(v)
    for pkg in PKGS:
        path = os.path.join(GAME, 'Original_GameData', pkg)
        if not os.path.exists(path):
            path = os.path.join(GAME, pkg)
        f = open(path, 'rb').read()
        for name, t, frags in erp.entries(f):
            if t != 'UIDF':
                continue
            root = pkgfmt.read(erp.fragment(f, frags[0]))
            for tplt in root.get('Templates') or []:
                tname = tplt[0].get('name').v if tplt[0].get('name') is not None else ''
                if name == TPL and tname == 'lcd_modern':
                    continue  # the dash's own template
                walk(tplt)
    return keep


def strip_stock(lcd, tpl, keep=()):
    """1.2.1: the game's own wheel screen out of the layout. Its 24 elements (133 nodes with their children) sat
    under the dash's backdrop, drawing nothing anyone saw, and took a quarter of the 512 nodes and the first places
    of the colour order. The dash's elements were cloned from some of them, which happens before this. The game's
    15 widgets stay (the template's enabled / disabled signals name two of them), with no nodes to drive: a widget
    with no node is one the game ships (animations, fuel, mods)."""
    kids = list(lcd.scene.get('children'))
    gone = [k for k in kids if not k.get('name').v.startswith('rd_') and k.get('name').v not in keep]
    hashes = set()
    for k in gone:
        hashes |= {djb2(n.get('name').v) for n in lcd.nodes(k)}
    lcd.scene.set('children', L([k for k in kids if not any(k is g for g in gone)]))
    lcd.scene0.set('nodeidlookup', L(V('ui32', v) for v in sorted({djb2(n.get('name').v) for n in lcd.nodes()})))
    dropped = 0

    def walk(c):
        nonlocal dropped
        items = list(c) if isinstance(c, L) else [v for _, v in c]
        if isinstance(c, L) and items and all(isinstance(x, L) for x in items) and \
                any(isinstance(d, D) and d.get('nodeId') is not None for x in items for d in x):
            keep = [x for x in items if not any(isinstance(d, D) and d.get('nodeId') is not None and
                                                d.get('nodeId').v in hashes for d in x)]
            dropped += len(items) - len(keep)
            c[:] = keep
            return
        for x in items:
            if isinstance(x, (D, L)):
                walk(x)
    for w in tpl.lcd[1]:
        if w[0].get('name') is None or not w[0].get('name').v.startswith('rd_'):
            walk(w)
    print(f'the game\'s wheel screen: {len(gone)} elements ({len(hashes)} nodes) out, {dropped} widget node path(s) '
          f'with them; kept for other templates: {", ".join(sorted(keep)) or "none"}')


def archive_check(lcd_data, tpl_data):
    """1.2.8: the launcher's rule for an edited archive (packages/core/src/games/f1_25/ui/check/archives.rs, from
    launcher 1.10.21): every node a template's layout step names that some scene of the archive had before the edit
    must still be in some scene's nodeidlookup after it, or the launcher refuses to start the game ("UI edit(s)
    break rules the game's UI loader enforces"). Checked here for both archives the dash edits, with every one of
    their templates (ours as built), so a layout that breaks it never ships (1.2.1-1.2.7 did: a player's report)."""
    def lookup(data):
        try:
            root = pkgfmt.read(data)
        except Exception:
            return set()
        return {x.v for sc in (root.get('scenelist') or []) for x in (sc.get('nodeidlookup') or [])}

    def node_ids(x, out):
        if isinstance(x, D):
            nid = x.get('nodeId')
            if nid is not None and getattr(nid, 't', None) == 'ui32':
                dn = x.get('debugName')
                out[nid.v] = dn.v if dn is not None else '?'
            for _, v in x:
                if isinstance(v, (D, L)):
                    node_ids(v, out)
        elif isinstance(x, L):
            for v in x:
                if isinstance(v, (D, L)):
                    node_ids(v, out)

    ours = lookup(lcd_data)
    problems = []
    for pkg in PKGS:
        path = os.path.join(GAME, 'Original_GameData', pkg)
        if not os.path.exists(path):
            path = os.path.join(GAME, pkg)
        f = open(path, 'rb').read()
        before, after, templates = set(), set(), []
        for name, t, frags in erp.entries(f):
            if t == 'UILayout':
                ids = lookup(erp.fragment(f, frags[0]))
                before |= ids
                after |= ours if name == LCD else ids
            elif t == 'UIDF':
                templates.append((name, tpl_data if name == TPL else erp.fragment(f, frags[0])))
        for name, data in templates:
            refs = {}
            node_ids(pkgfmt.read(data), refs)
            lost = sorted({refs[i] for i in refs if i in before and i not in after})
            if lost:
                problems.append(f'{pkg.rsplit("/", 1)[-1]}: {name.rsplit("/", 1)[-1]} names {", ".join(lost)}, which no '
                                f'scene of its archive has any more')
    if problems:
        raise SystemExit('the launcher would refuse this layout (a template names a node the build removed):\n  ' +
                         '\n  '.join(problems))
    print(f'archive check: every template of {len(PKGS)} archive(s) finds its nodes (the launcher\'s rule)')


TEXT_SCALE_MAX = 1.9  # 2.0.3: the largest text scale that has loaded in game


def order_widgets(tpl):
    """The game applies colourOverride to the first ~128 widgets of the template only (0.4.33: the BEHIND gap at
    widget 122 coloured, the tyre temperatures from 126 on and everything after white). The game's own widgets
    stay first; then ours with a colour (the race page's before the rest as built, every car's before the Ferrari
    copies), then the rest."""
    ws = list(tpl.lcd[1])
    ours = [w for w in ws if w[0].get('name') is not None and w[0].get('name').v.startswith('rd_')]
    stock = [w for w in ws if not any(w is o for o in ours)]

    def coloured(w):
        return w[0].get('colourOverride') is not None

    def ferrari_copy(w):
        return w[0].get('name').v.endswith('_f_w')
    col = [w for w in ours if coloured(w) and not ferrari_copy(w)]
    col_f = [w for w in ours if coloured(w) and ferrari_copy(w)]
    # 2.1.2: the dark writing on the alert, pop-up and flag boxes first (the BOX CONFIRMED alert's black text drew
    # white at coloured places 47 / 55, the last ones; 1.6.6's dark subtitle the same while its title, earlier, was
    # black): the colour seems to fail for the last coloured widgets
    def first(w):
        nm = w[0].get('name').v
        return nm.startswith(('rd_row_', 'rd_pop_', 'rd_full_', 'rd_mode_', 'rd_fl_', 'rd_sc_bar'))
    col = [w for w in col + col_f if first(w)] + [w for w in col if not first(w)]
    col_f = [w for w in col_f if not first(w)]
    rest = [w for w in ours if not coloured(w)]
    # 1.2.1: the game's widgets last (strip_stock left them no nodes), so ours take the first places
    tpl.lcd[1][:] = col + col_f + rest + stock
    last = len(col) - 1
    last_f = last + len(col_f)
    print(f'colour widgets: every car\'s up to widget {last}, the Ferrari copies up to {last_f} (colour reaches widget 98, tested)')
    # 2026-11-25 colour tests: red came out up to widget 98 / node 104 and white from widget 104 / node 110 (the
    # same with the game's HUD on or off); 1.2.18's Ferrari copies reached exactly widget 98 / node 104 and worked
    if last_f > 98:
        raise SystemExit(f'the coloured widgets reach widget {last_f}: the game colours up to widget 98 (tested)')
    # 2.0.15: 2.0.14's Ferrari grid screen lost colours (REV, pop-ups, STRAIGHT white) at 84 coloured widgets; 2.0.11-13
    # at 48 were fine. Kept at or under 64 until the real limit is known
    # 2.1.0: per screen (screen.json colour_limit): the classic display ran with 96 in 1.5.5
    cap = json.load(open(os.path.join(ROOT, 'screens', SCREEN, 'screen.json'), encoding='utf-8')).get('colour_limit', 70)  # 2.3.12: 64 -> 70 (the Red Bull screen runs 70)
    if last_f >= cap:
        print('coloured:', ' '.join(w[0].get('name').v for w in col + col_f))
        raise SystemExit(f'{last_f + 1} coloured widgets: past the screen limit {cap} (2.0.14 lost its colours at 84); use boxes')


# 2.3.20: the game keeps a node's child count in one byte. With more than 255 top-level nodes it only walks the first
# (count % 256) of them each frame, and at the session's end it only cleans up those: the rest keep pointers into freed
# memory (the crash at F1_25.exe+0x133db6e2). The walk (F1_25.exe+0x4169bf0) also has a 256-entry stack, takes all of a
# node's children at once and aborts past it (a custom layout of 753 nodes, 2.3.4). So the nodes without a colour go
# into small groups, empty nodes at the origin, in their order. The coloured ones stay at the top level, where the game
# is known to colour them, and so does a node with children (the deployment bar's holder, played by its clip).
# A nested node's elementId is the hash of its dotted path ("group.node") in every stock layout, not of its name.
# 2.3.22: a widget names a nested node by its own name alone, as at the top level: a second part of a path steps into
# another layout (an XRef node's), never from a parent to its child. 2.1.7 and 2.3.20 wrote [parent, child]: the game
# found no node, no switch worked and every screen drew at once.
GROUP_SIZE = 64
WALK_STACK_MAX = 224  # of the game's 256


def walk_stack(root):
    """The most entries the game's walk of the screen has on its stack at once."""
    stack, most, n = [], 0, root
    while True:
        kids = list(n.get('children')) if n is not None else []
        if kids:  # the node itself again (after its children), the later children, then on with the first
            stack.append(None)
            stack.extend(reversed(kids[1:]))
            most = max(most, len(stack))
            n = kids[0]
        elif stack:
            n = stack.pop()
        else:
            return most


def group_nodes(lcd, tpl):
    """2.3.20: the top-level nodes without a colour under groups of GROUP_SIZE (see above), their ids with them; the
    widgets' paths stay (one name)."""
    coloured = {d.get('debugName').v for w in tpl.lcd[1] if w[0].get('colourOverride') is not None
                for path in w[4] for d in path}
    runs, order = [], []  # order: a node, or the number of a run of nodes
    was = False
    for k in list(lcd.scene.get('children')):
        nm = k.get('name').v
        if not nm.startswith('rd_') or nm in coloured or len(k.get('children')):
            order.append(k)
            was = False
            continue
        if not was or len(runs[-1]) >= GROUP_SIZE:
            runs.append([])
            order.append(len(runs) - 1)
            was = True
        runs[-1].append(k)
    groups = []
    for i, run in enumerate(runs):
        g = lcd.add_null(f'rd_g{i:02d}')
        for k in run:
            nm = k.get('name').v
            k.set('elementId', V('ui32', djb2(f'rd_g{i:02d}.{nm}')))
            g.get('children').append(k)
        groups.append(g)
    lcd.scene.set('children', L(groups[o] if isinstance(o, int) else o for o in order))
    most, stack = max(len(n.get('children')) for n in lcd.nodes()), walk_stack(lcd.scene)
    print(f'node groups: {len(groups)}, top level {len(order)}, most children {most} of 255, walk stack {stack} of 256')
    if most > 255 or stack > WALK_STACK_MAX:
        raise SystemExit(f'the screen tree is too wide for the game: {most} children, walk stack {stack}')


def order_nodes(lcd, tpl):
    """Colour overrides reach the first nodes of the layout only, about the stock layout's 133 (0.4.36: the BEHIND
    gap at node 131 coloured, the tyre temperatures from node 135 white, whatever the widget order). The nodes the
    coloured widgets drive come first, in the widgets' order (every car's, then the Ferrari copies)."""
    kids = list(lcd.scene.get('children'))
    by_name = {k.get('name').v: k for k in kids}
    first, seen = [], set()
    last_every = -1
    for w in tpl.lcd[1]:
        if w[0].get('colourOverride') is None or w[0].get('name') is None:
            continue
        for path in w[4]:
            for d in path:
                nm = d.get('debugName').v
                if nm in by_name and nm not in seen:
                    seen.add(nm)
                    first.append(by_name[nm])
                    if not w[0].get('name').v.endswith('_f_w'):
                        last_every = len(first)
    stock = [k for k in kids if not k.get('name').v.startswith('rd_')]
    rest = [k for k in kids if k.get('name').v.startswith('rd_') and k.get('name').v not in seen]
    lcd.scene.set('children', L(stock + first + rest))
    print(f'colour nodes: every car\'s up to node {len(stock) + last_every - 1}, the Ferrari copies up to '
          f'{len(stock) + len(first) - 1} (colour reaches node 104, tested)')
    # The limit taken as 128 (a power of two; 2026-11-19 photos: node 113 coloured, 135 white, in the file as
    # written). Before 1.0.19 this printout described an order the written file never had.
    if len(stock) + len(first) - 1 > 104:  # tested 2026-11-25: node 104 coloured, node 110 white
        raise SystemExit('the coloured nodes (the Ferrari copies too) reach past node 104, the tested limit: cut some')


# ------------------------------------------------------------------ the 2026 team logo set
LOGO_FROM = '2025_asset_groups/ui_package/flow_frontend.erp'
LOGO_SOURCE = 'eaid://ui_package/art/texture_arrays/overrides.uidb/overrides.team_logos.f1_2026.texarray.image'
LOGO_IMAGE = 'eaid://ui_package/art/textures/rd_team_logos.tif.image'


def team_logo_keys():
    """The 2026 team logo set's keys in slice order, from the game's overrides.uidb (databases.erp)."""
    path = os.path.join(GAME, '2025_asset_groups', 'ui_package', 'databases.erp')
    f = open(path, 'rb').read()
    for name, t, frags in erp.entries(f):
        if name.endswith('/overrides.uidb'):
            root = pkgfmt.read(b''.join(erp.fragment(f, fr) for fr in frags))
            break
    else:
        raise SystemExit('overrides.uidb not found in ' + path)

    def child(container, name):  # Contents is keyed by name at the top, a list of named entries further in
        c = container.get('Contents')
        if isinstance(c, D):
            return c.get(name)
        return next(x for x in c if x.get('Name').v == name)
    group = child(child(root.get('overrides'), 'team_logos'), 'f1_2026')
    assert group.get('TextureArrayName').v.endswith('overrides.team_logos.f1_2026.texarray')
    return [e.get('Name').v for e in group.get('Contents')]


# ------------------------------------------------------------------ animation clips (colour)
# A clip is an AnimClip resource with two fragments: "temp" (a !pkg ANIM tree: packets of channels such as
# Alpha and DiffuseColour, each pointing into the key data) and "syst" (the key data: little-endian floats).
# The stock static-colour clips (info_lap_time, speedo_value, ...) hold, in order: Alpha times [0, 1], Alpha
# keys, DiffuseColour times [0, 1], DiffuseColour keys. A key component is 5 floats: value, in-handle
# (value, time), out-handle (value, time); a colour key is R, G, B, A components.
CLIP_LIKE = LCD + '/info_lap_time?context=animation'
LIST = L  # the list helper, for code inside main (where L is a local label size)


def car_shape(art):
    """2.3.27: the whole car's shape (every part of art/car, a little wider, its gaps closed) on the 1672 x 944 canvas."""
    from PIL import Image, ImageChops, ImageDraw, ImageFilter

    def grow(im, n, op):  # n px out (lighter) or in (darker), as an octagon: a square step, then a cross
        for i in range(n):
            ds = [(1, 0), (-1, 0), (0, 1), (0, -1)] + ([(1, 1), (1, -1), (-1, 1), (-1, -1)] if i % 2 else [])
            out = im
            for dx, dy in ds:
                out = op(out, ImageChops.offset(im, dx, dy))
            im = out
        return im
    shape = Image.new('L', (1672, 944), 0)
    for f in sorted(os.listdir(art)):
        canvas = Image.new('L', (1672, 944), 0)
        canvas.paste(Image.open(os.path.join(art, f)).convert('RGBA').getchannel('A'), (0, 0))
        shape = ImageChops.lighter(shape, canvas)
    shape = shape.point(lambda v: 255 if v > 24 else 0)
    shape = grow(shape, 44, ImageChops.lighter)  # out, the holes inside filled, back in: a 7 px rim stays
    hole = shape.copy()
    ImageDraw.floodfill(hole, (0, 0), 255)
    shape = ImageChops.lighter(shape, ImageChops.invert(hole))
    shape = grow(shape, 37, ImageChops.darker)
    return shape.filter(ImageFilter.GaussianBlur(1))


def clip_keys(rgba, alpha=1.0):
    import struct

    def comp(v, t):  # a flat Bezier key at time t of a 0..1 clip
        return [v, v, max(0.0, t - 1 / 3), v, min(1.0, t + 1 / 3)] if t else [v, v, 0.0, v, 1 / 3]

    def key2(v):  # keys at t=0 and t=1
        return [v, v, 0.0, v, 0.3333], [v, v, 0.6667, v, 1.0]

    fl = [0.0, 1.0]
    a0, a1 = key2(alpha)
    fl += a0 + a1
    fl += [0.0, 1.0]
    k0, k1 = [], []
    for v in rgba:
        x, y = key2(v)
        k0 += x
        k1 += y
    fl += k0 + k1
    assert len(fl) == 54
    return struct.pack('<54f', *fl)


def main():
    lcd = Layout(stock(LCD, 'UILayout'))
    tpl = Template(stock(TPL, 'UIDF'))
    clip_temp, clip_syst = stock_frags(CLIP_LIKE, 'AnimClip')
    assert len(clip_syst) == 216
    clips = {}  # resource -> (temp, syst) to add
    files = {}

    def colour_clip(node, rgba):
        res = f'{LCD}/{node}?context=animation'
        clips[res] = (clip_temp, clip_keys(rgba))
        lcd.node(node).set('anims', LIST([D([('asset', V('str', res))])]))  # LIST: main's sections use L as a size

    # ---- 0.4.0: the dash layout, from the user's mock-ups (1670 x 942 px; race page and car page)
    # The screen is about x -2.56..2.56, y -1.5..1.5. Positions are given in the mock-up's pixels and converted.
    # Text is centred on its position; a text's scale grows it right from its box's left edge, so centred() places
    # it that much to the left. Colours are colourOverride on the widgets; shapes are the white divider mesh.
    # Values starting with '#ui_menu_data.hud_' are written by the plugin.
    WHITE, GREY, LABEL = (240, 240, 240), (120, 120, 126), (235, 235, 235)
    GREEN, RED, YELLOW = (40, 225, 60), (245, 45, 45), (250, 230, 40)
    BLUE, CYAN, AMBER = (40, 140, 255), (40, 230, 255), (240, 160, 20)
    LINE = (185, 185, 192)
    H = '#ui_menu_data.hud_rdash_'

    def X(px):
        return (px - 835) * 0.003066

    def Y(py):
        return (471 - py) * 0.003185

    def W(px):
        return px * 0.003066

    # The game's own elements stay where they are, under an opaque backdrop: the dash draws on layers above it.
    # (Moving the game's mask and window elements off the screen is avoided; the stock gear digit stays under the
    # backdrop too, the dash has its own.)
    L_BACK, L_SHAPE, L_PART, L_TEXT, L_POP, L_POPTEXT = 50, 55, 56, 60, 64, 66
    # 1.3.11: rd_backdrop stays (its name marks the file as a dash addon's; test pads copy it) but hidden: the
    # backdrop and the SC / red flag tints are material-coloured boxes (made below, after box()), which free the
    # three colour slots their colourOverride took
    lcd.add_rect('rd_backdrop', -3.0, -1.75, 6.0, 3.5, layer=L_BACK)
    tpl.add_group('rd_backdrop_group', ['rd_backdrop'], H + 'none')

    def centred(x, width, scale):
        return x - width * (scale - 1.0) / 2.0

    # ---- the 2026 Ferrari's wheel: its screen bends the display (two panels each way, hinged at the centre
    # lines). There the text and lines are drawn from copies placed against the bend (tools/ferrari_2026_warp.json,
    # measured from a calibration grid screenshot): every text has a copy at its corrected spot, every switch over
    # them comes in two, <name>_n (any other car) and <name>_f (the Ferrari), which the plugin writes from <name>.
    warp = json.load(open(os.path.join(ROOT, 'tools', 'ferrari_2026_warp.json')))
    wxs, wys, wdx, wdy = warp['xs'], warp['ys'], warp['dx'], warp['dy']
    import bisect

    def ferrari(px, py):
        """Where to draw a canvas point on the Ferrari's screen. 1.2.20: where it is on every other car (the
        archive op from ferrari_screen.py maps that screen straight); the bend table is kept for reference."""
        return px, py
        # until 1.2.19: bilinear in the measured table
        px, py = min(max(px, 0.0), 1670.0), min(max(py, 0.0), 942.0)
        i = min(max(bisect.bisect_right(wxs, px) - 1, 0), len(wxs) - 2)
        k = min(max(bisect.bisect_right(wys, py) - 1, 0), len(wys) - 2)
        tx = (px - wxs[i]) / (wxs[i + 1] - wxs[i])
        ty = (py - wys[k]) / (wys[k + 1] - wys[k])

        def at(t):
            return ((1 - ty) * ((1 - tx) * t[k][i] + tx * t[k][i + 1]) +
                    ty * ((1 - tx) * t[k + 1][i] + tx * t[k + 1][i + 1]))
        return px + at(wdx), py + at(wdy)

    split = set()  # the switches the plugin writes as <name>_n / <name>_f
    DEFAULT_FER = [None]  # 1.2.22: 'none' while the pages the Ferrari draws its own way are built

    def team_leaf(visible, suf):  # 2.0.0: one screen: the leaf itself
        return visible or H + 'all'

    def _old_team_leaf(visible, suf):
        """1.2.27: a split switch's copy for one team layout set: 't' any team's pages, 'f' Ferrari, 'm' McLaren,
        'e' Mercedes (1.2.31)."""
        leaf = (visible or H + 'all')[len(H):]
        split.add(leaf)
        return H + leaf + '_' + suf

    GENERAL = set()  # 1.5.6: the general display's switches: what they show is not built (every car has team pages)

    def split_leaf(visible):
        leaf = (visible or H + 'all')[len(H):]
        assert (visible or H).startswith(H), visible
        split.add(leaf)
        GENERAL.add(H + leaf + '_n')
        return H + leaf + '_n', H + leaf + '_f'

    def text(name, px, py, dbentry, colour=WHITE, scale=1.0, style='OSD_24_bold', wpx=330, value='',
             visible=None, page=None, layer=None, fer=None):
        """fer (1.2.18, the Ferrari race page): None places the Ferrari copy against the bend at the same spot;
        'none' makes no Ferrari copy (a page 0 value the Ferrari page doesn't show); a dict (x, y, and optionally
        scale, wpx) places the Ferrari copy there instead, on the Ferrari's own page 0 layout."""
        if page is not None and visible is None:
            visible = H + f'p{page}'  # that page only (a value with its own switch has the page in it)
        if colour == GREY:  # the "unknown" grey: plain white text (no colour override to spend)
            colour = None
        if fer is None:
            fer = DEFAULT_FER[0]
        if fer is None:  # 1.2.20: one copy for every car, the 2026 Ferrari's screen is straight now
            vis_n, vis_f = visible or H + 'all', None
        else:
            vis_n, vis_f = split_leaf(visible)
        fx, fy, fscale, fwpx = px, py, scale, wpx
        if isinstance(fer, dict) and fer.get('suf'):
            vis_f = team_leaf(visible, fer['suf'])
        if isinstance(fer, dict):
            fx, fy = fer['x'], fer['y']
            fscale, fwpx = fer.get('scale', scale), fer.get('wpx', wpx)
        copies = [(name, (px, py), vis_n, scale, wpx)]
        fcolour = fer.get('colour', colour) if isinstance(fer, dict) else colour  # 1.2.24
        if fer is not None and fer != 'none':
            copies.append((name + '_f', ferrari(fx, fy), vis_f, fscale, fwpx))
        for nm, (x, y), vis, scale, wpx in copies:
            if vis in GENERAL:  # 1.5.6: the general display's copy
                continue
            w = W(wpx)
            px, py = (fx, fy) if nm.endswith('_f') else (px, py)
            n = lcd.add_text(nm, 'speedo_value', centred(X(x), w, scale), Y(y), width=w,
                             layer=L_TEXT if layer is None else layer, style=style)
            if scale != 1.0:
                lcd.move(nm, sx=scale, sy=scale)
            if nm.endswith('_f'):
                # the Ferrari copy turned against the screen's tilt where it sits (each of the wheel's four screen
                # panels is tilted a little): the tilt of a level line through the text's middle, across its width
                # (a text over the centre crease gets the average). Its scale grows it from its box's left edge,
                # taken as the turn's pivot too: the node moves so the text's middle stays put.
                half = min(wpx * scale, 500) / 2
                (ax, ay), (bx, by) = ferrari(px - half, py), ferrari(px + half, py)
                theta = -math.atan2(by - ay, bx - ax)  # canvas y runs down, the node's up
                if abs(theta) > 0.002:
                    n.set('rotation', V('quat', (0.0, 0.0, math.sin(theta / 2), math.cos(theta / 2), )))
                    r = w * scale / 2
                    p = list(n.get('position').v)
                    p[0] += r * (1 - math.cos(theta))
                    p[1] -= r * math.sin(theta)
                    n.set('position', V('vec3', tuple(p)))
            db = fer['db'] if nm.endswith('_f') and isinstance(fer, dict) and 'db' in fer else dbentry
            tpl.add_label(f'{nm}_w', nm, db, value=value, colour=fcolour if nm.endswith('_f') else colour,
                          visible=vis)

    def label(name, px, py, value, page=None, visible=None, scale=1.0, colour=LABEL, fer=None):
        text(name, px, py, H + 'none', colour=colour, style='OSD_14_regular', value=value, wpx=326, scale=scale,
             visible=visible, page=page, fer=fer)

    PART_G, PART_A, PART_R, PART_N = (70, 230, 70), (255, 170, 30), (245, 50, 50), (120, 120, 128)
    BODY, SUSP = (150, 150, 158), (120, 120, 128)
    QUAD, SLOT = 'mod_1_icon_bg', 'mod_icon_bg'
    MAT_DIR = 'eaid://ui_package/art/osd/materials/steering_lcd_display/'
    EMB_DIR = 'eaid://ui_package/art/osd/components/steering_lcd_display/'
    stock_material = stock_frags('eaid://ui_package/art/materials/lcd_default.material', 'GfxMaterialRes')[0]
    from PIL import Image
    textures, materials, bindings = [], [], []  # (resource, type, [source files])

    def car_texture(stem):
        """The part's texture from art/car/<stem>.png, cropped to its shape (2 px spare, 4 px blocks), named so
        its view path has the stock texture's 46 characters; its box in the canvas's pixels."""
        im = Image.open(os.path.join(ROOT, 'art', 'car', stem + '.png')).convert('RGBA')
        alpha = im.getchannel('A')
        bx0, by0, bx1, by1 = alpha.getbbox()
        x0, y0 = max(0, bx0 - 2), max(0, by0 - 2)
        w, h = (bx1 + 2 - x0 + 3) // 4 * 4, (by1 + 2 - y0 + 3) // 4 * 4
        crop = alpha.crop((x0, y0, x0 + w, y0 + h))  # past the canvas edge reads as 0
        tag = f'rd_car_p_{len(textures) // 2:02d}'
        view_res = f'eaid://ui_package/art/textures/{tag}.tif'
        image_res = view_res + '.image'
        rel = OUTP + '/tex/' + tag
        files[rel + '.head'] = texture.surface_head(w, h)
        files[rel + '.pixels'] = texture.bc7_white(crop.tobytes(), w, h)
        files[rel + '.view'] = texture.view(image_res)
        textures.append((image_res, 'GfxSurfaceRes', [rel + '.head', rel + '.pixels']))
        textures.append((view_res, 'GfxSRVResource', [rel + '.view']))
        return tag, view_res, (x0, y0, x0 + w, y0 + h)

    tex_same = {}  # 1.4.4: (crop, pixels) -> the texture already made from them
    tex_crop = {}  # 1.3.12: a cropped picture's part of its full canvas (fractions), by view resource
    quad_mats = {}  # 1.3.12: material bytes -> its binding resource, shared by every quad that draws the same
    box_palette = []  # 1.4.6: the box colours so far; a box within BOX_TOL of one takes it (one material, not two)
    BOX_TOL = 10      # per channel, of 255: not visible on the wheel screen
    WHITE_VIEW = 'eaid://ui_package/art/textures/rd_ovl_wht0.tif'

    def car_quad(name, view_res, box, colour, visible, layer, parent=None):
        """A quad over box drawing the texture in colour, shown by the leaf visible."""
        if visible in GENERAL:  # 1.5.6: the general display's copy
            return
        # 1.4.6: the game aborts creating the wheel screen past ~310-322 materials an archive (1.4.5's new Red Bull
        # pages: 322 crashed every time; 309 and less loaded), so near-identical box colours share one material
        if view_res == WHITE_VIEW:
            c3 = tuple(colour[:3])
            near = next((p for p in box_palette if max(abs(a - b) for a, b in zip(c3, p)) <= BOX_TOL), None)
            if near is None:
                box_palette.append(c3)
            else:
                colour = near + tuple(colour[3:])
        x0, y0, x1, y1 = box
        if view_res in tex_crop:  # 1.3.12: a cropped picture covers only its part of the box
            f0, g0, f1, g1 = tex_crop[view_res]
            w, h = box[2] - box[0], box[3] - box[1]
            x0, y0, x1, y1 = box[0] + f0 * w, box[1] + g0 * h, box[0] + f1 * w, box[1] + g1 * h
        # 1.3.12: quads with the same texture and colour share one material and binding (1.3.11 made 1,520 of each
        # an archive, only 283 different, and the game aborted opening the garage screen; 1.3.7's 1,222 had worked)
        mat = texture.material(stock_material, view_res, colour)
        emb_res = quad_mats.get(mat)
        if emb_res is None:
            mat_res = MAT_DIR + name + '.material'
            emb_res = EMB_DIR + name + '.emb?context=default'
            files[f'{OUTP}/tex/{name}.material'] = mat
            files[f'{OUTP}/tex/{name}.emb'] = texture.binding([(SLOT, mat_res)])
            materials.append((mat_res, 'GfxMaterialRes', [f'{OUTP}/tex/{name}.material']))
            bindings.append((emb_res, 'GfxMatBindRes', [f'{OUTP}/tex/{name}.emb']))
            quad_mats[mat] = emb_res
        n = lcd.add_rect(name, X(x0), Y(y1), W(x1 - x0), Y(y0) - Y(y1), layer=layer, like=QUAD)
        n.get('geoms')[0].set('materialid', V('str', emb_res))
        if parent:  # 2.1.7: under a parent (in game a child's own switch does nothing: the parent's alone shows it)
            lcd.reparent(name, parent)
        tpl.add_group(f'{name}_group', [f'{parent}/{name}' if parent else name], visible)

    part_stems = []  # the damage parts, for the grey base car
    # 1.2.22: the Ferrari car page draws the same car smaller, in its box (370..1518 x 175..560, inset)
    _cb = None
    for f in os.listdir(os.path.join(ROOT, 'art', 'car')):
        bb = Image.open(os.path.join(ROOT, 'art', 'car', f)).convert('RGBA').getchannel('A').getbbox()
        if bb:
            _cb = bb if _cb is None else (min(_cb[0], bb[0]), min(_cb[1], bb[1]), max(_cb[2], bb[2]),
                                           max(_cb[3], bb[3]))
    _tx0, _ty0, _tx1, _ty1 = 392, 192, 1496, 543
    _k = min((_tx1 - _tx0) / (_cb[2] - _cb[0]), (_ty1 - _ty0) / (_cb[3] - _cb[1]))
    _ox = (_tx0 + _tx1) / 2 - _k * (_cb[0] + _cb[2]) / 2
    _oy = (_ty0 + _ty1) / 2 - _k * (_cb[1] + _cb[3]) / 2

    _mx0, _my0, _mx1, _my1 = 140 * 1670 / 1280, 150 * 1670 / 1280, 1150 * 1670 / 1280, 503 * 1670 / 1280
    _mk = min((_mx1 - _mx0) / (_cb[2] - _cb[0]), (_my1 - _my0) / (_cb[3] - _cb[1]))
    _mox = (_mx0 + _mx1) / 2 - _mk * (_cb[0] + _cb[2]) / 2
    _moy = (_my0 + _my1) / 2 - _mk * (_cb[1] + _cb[3]) / 2

    _ex0, _ey0, _ex1, _ey1 = 125 * 1670 / 1280, 112 * 1670 / 1280, 1160 * 1670 / 1280, 478 * 1670 / 1280
    _ek = min((_ex1 - _ex0) / (_cb[2] - _cb[0]), (_ey1 - _ey0) / (_cb[3] - _cb[1]))
    _eox = (_ex0 + _ex1) / 2 - _ek * (_cb[0] + _cb[2]) / 2
    _eoy = (_ey0 + _ey1) / 2 - _ek * (_cb[1] + _cb[3]) / 2

    _bx0, _by0, _bx1, _by1 = 270 * 1670 / 1280, 30 * 1670 / 1280, 1110 * 1670 / 1280, 330 * 1670 / 1280  # 1.4.5
    _bk = min((_bx1 - _bx0) / (_cb[2] - _cb[0]), (_by1 - _by0) / (_cb[3] - _cb[1]))
    _box_ = (_bx0 + _bx1) / 2 - _bk * (_cb[0] + _cb[2]) / 2
    _boy = (_by0 + _by1) / 2 - _bk * (_cb[1] + _cb[3]) / 2

    _ax0, _ay0, _ax1, _ay1 = 120 * 1670 / 1280, 75 * 1670 / 1280, 1160 * 1670 / 1280, 400 * 1670 / 1280
    _ak = min((_ax1 - _ax0) / (_cb[2] - _cb[0]), (_ay1 - _ay0) / (_cb[3] - _cb[1]))
    _aox = (_ax0 + _ax1) / 2 - _ak * (_cb[0] + _cb[2]) / 2
    _aoy = (_ay0 + _ay1) / 2 - _ak * (_cb[1] + _cb[3]) / 2

    _wx0, _wy0, _wx1, _wy1 = 190 * 1670 / 1280, 25 * 1670 / 1280, 1095 * 1670 / 1280, 335 * 1670 / 1280
    _wk = min((_wx1 - _wx0) / (_cb[2] - _cb[0]), (_wy1 - _wy0) / (_cb[3] - _cb[1]))
    _wox = (_wx0 + _wx1) / 2 - _wk * (_cb[0] + _cb[2]) / 2
    _woy = (_wy0 + _wy1) / 2 - _wk * (_cb[1] + _cb[3]) / 2

    _ux0, _uy0, _ux1, _uy1 = 65 * 1670 / 1280, 30 * 1670 / 1280, 1225 * 1670 / 1280, 440 * 1670 / 1280
    _uk = min((_ux1 - _ux0) / (_cb[2] - _cb[0]), (_uy1 - _uy0) / (_cb[3] - _cb[1]))
    _uox = (_ux0 + _ux1) / 2 - _uk * (_cb[0] + _cb[2]) / 2
    _uoy = (_uy0 + _uy1) / 2 - _uk * (_cb[1] + _cb[3]) / 2

    _hx0, _hy0, _hx1, _hy1 = 60 * 1670 / 1280, 96 * 1670 / 1280, 1160 * 1670 / 1280, 370 * 1670 / 1280  # 1.5.3
    _hk = min((_hx1 - _hx0) / (_cb[2] - _cb[0]), (_hy1 - _hy0) / (_cb[3] - _cb[1]))
    _hox = (_hx0 + _hx1) / 2 - _hk * (_cb[0] + _cb[2]) / 2
    _hoy = (_hy0 + _hy1) / 2 - _hk * (_cb[1] + _cb[3]) / 2

    _lx0, _ly0, _lx1, _ly1 = 140 * 1670 / 1280, 125 * 1670 / 1280, 1240 * 1670 / 1280, 590 * 1670 / 1280
    _lk = min((_lx1 - _lx0) / (_cb[2] - _cb[0]), (_ly1 - _ly0) / (_cb[3] - _cb[1]))
    _lox = (_lx0 + _lx1) / 2 - _lk * (_cb[0] + _cb[2]) / 2
    _loy = (_ly0 + _ly1) / 2 - _lk * (_cb[1] + _cb[3]) / 2

    _cx0, _cy0, _cx1, _cy1 = 140 * 1670 / 1280, 95 * 1670 / 1280, 1150 * 1670 / 1280, 445 * 1670 / 1280
    _ck = min((_cx1 - _cx0) / (_cb[2] - _cb[0]), (_cy1 - _cy0) / (_cb[3] - _cb[1]))
    _cox = (_cx0 + _cx1) / 2 - _ck * (_cb[0] + _cb[2]) / 2
    _coy = (_cy0 + _cy1) / 2 - _ck * (_cb[1] + _cb[3]) / 2

    _vx0, _vy0, _vx1, _vy1 = 30 * 1670 / 1280, 95 * 1670 / 1280, 810 * 1670 / 1280, 380 * 1670 / 1280
    _vk = min((_vx1 - _vx0) / (_cb[2] - _cb[0]), (_vy1 - _vy0) / (_cb[3] - _cb[1]))
    _vox = (_vx0 + _vx1) / 2 - _vk * (_cb[0] + _cb[2]) / 2
    _voy = (_vy0 + _vy1) / 2 - _vk * (_cb[1] + _cb[3]) / 2

    def fit_map(bx):
        """1.4.7: the car fitted (its own proportions) and centred in bx (mock-up pixels)."""
        x0, y0, x1, y1 = (v * 1670 / 1280 for v in bx)
        k = min((x1 - x0) / (_cb[2] - _cb[0]), (y1 - y0) / (_cb[3] - _cb[1]))
        ox = (x0 + x1) / 2 - k * (_cb[0] + _cb[2]) / 2
        oy = (y0 + y1) / 2 - k * (_cb[1] + _cb[3]) / 2
        return lambda b: (ox + k * b[0], oy + k * b[1], ox + k * b[2], oy + k * b[3])

    # 1.4.7: pairs of teams share one car drawing (each copy is ~80 nodes; 1.4.5's 2,626 nodes made the game abort
    # creating the wheel screen), fitted in the area both designs leave for the car

    SC_CAR = json.load(open(os.path.join(ROOT, 'screens', SCREEN, 'screen.json'), encoding='utf-8')).get('car')         or [140, 120, 1140, 440]
    # 2.1.0: the classic screen draws the car art as drawn (the whole canvas, as 1.5.5 did), not fitted to a box
    _kind = json.load(open(os.path.join(ROOT, 'screens', SCREEN, 'screen.json'), encoding='utf-8')).get('kind')
    sc_car = (lambda bx: bx) if _kind == 'classic' else fit_map(tuple(SC_CAR))

    # 2.3.27: a car page with a bright background (screen.json "car_back": {"pages", "colour"}, the Mercedes's yellow
    # one under a safety car) draws the car's own shape in a dark colour under the car, so its colours read as on
    # black. The car then sits CAR_UP layers higher: the page's colour (51), the shape (52), the car (53-59)
    CAR_BACK = json.load(open(os.path.join(ROOT, 'screens', SCREEN, 'screen.json'), encoding='utf-8')).get('car_back')
    CAR_UP = 2 if CAR_BACK else 0

    def car_part(stem, key, layer):
        """A damage part: a copy per colour, each shown by its own leaf (c<g|a|r>_<key>); 2.0.0: one copy, in the
        screen's car area. While its damage is unknown none shows and the grey base car shows through."""
        tag, view_res, box = car_texture(stem)
        part_stems.append(stem)
        for c, colour in (('g', PART_G), ('a', PART_A), ('r', PART_R)):
            car_quad(f'{tag}_{c}', view_res, sc_car(box), colour, H + f'c{c}_{key}', layer + CAR_UP)

    def car_fixed(stem, colour, layer):
        """A part not coloured by damage: shown on the car page."""
        tag, view_res, box = car_texture(stem)
        car_quad(f'{tag}_f', view_res, sc_car(box), colour, H + 'p1', layer + CAR_UP)

    def overlay_texture(tag, alpha):
        """A full-canvas texture from an alpha picture (1672 x 944, the canvas's full resolution since 1.5.9; 836 x 472
        half of it, as every picture was before), named tag (11 characters, so its view path has the stock texture's
        46)."""
        assert len(tag) == 11 and alpha.size in ((836, 472), (1672, 944))
        if alpha.size == (1672, 944):  # 1.5.10: half again (1.5.9's full resolution looked no different in game)
            alpha = alpha.resize((836, 472), Image.LANCZOS)
        TW, TH = alpha.size
        view_res = f'eaid://ui_package/art/textures/{tag}.tif'
        image_res = view_res + '.image'
        rel = OUTP + '/tex/' + tag
        # 1.3.12: cropped to what it draws (4 px blocks): most pictures are a few names on an empty canvas, and the
        # full 836 x 472 of each came to 36 MB; car_quad draws a cropped texture over its part of the quad's box
        bb = alpha.getbbox() or (0, 0, 4, 4)
        cx0, cy0 = bb[0] // 4 * 4, bb[1] // 4 * 4
        cx1, cy1 = min(TW, -(-bb[2] // 4) * 4), min(TH, -(-bb[3] // 4) * 4)
        alpha = alpha.crop((cx0, cy0, cx1, cy1))
        # 1.4.4: a picture identical to one made already (same crop, same pixels) is that one's texture
        same = tex_same.get((cx0, cy0, cx1, cy1, alpha.tobytes()))
        if same is not None:
            return same
        tex_same[(cx0, cy0, cx1, cy1, alpha.tobytes())] = view_res
        tex_crop[view_res] = (cx0 / TW, cy0 / TH, cx1 / TW, cy1 / TH)
        files[rel + '.head'] = texture.surface_head(cx1 - cx0, cy1 - cy0)
        files[rel + '.pixels'] = texture.bc7_white(alpha.tobytes(), cx1 - cx0, cy1 - cy0)
        files[rel + '.view'] = texture.view(image_res)
        textures.append((image_res, 'GfxSurfaceRes', [rel + '.head', rel + '.pixels']))
        textures.append((view_res, 'GfxSRVResource', [rel + '.view']))
        return view_res

    def white_texture():
        """An 8 x 8 white texture (once), for the boxes: a material-coloured quad over it draws a box."""
        tag = 'rd_ovl_wht0'
        view_res = f'eaid://ui_package/art/textures/{tag}.tif'
        if not any(t[0] == view_res for t in textures):
            image_res = view_res + '.image'
            rel = OUTP + '/tex/' + tag
            files[rel + '.head'] = texture.surface_head(8, 8)
            files[rel + '.pixels'] = texture.bc7_white(bytes([255]) * 64, 8, 8)
            files[rel + '.view'] = texture.view(image_res)
            textures.append((image_res, 'GfxSurfaceRes', [rel + '.head', rel + '.pixels']))
            textures.append((view_res, 'GfxSRVResource', [rel + '.view']))
        return view_res

    # 2.1.1: the screen's marker: a tiny texture named after the screen (rd_scr_<first 4 letters of its id>), in the
    # wheel screen's archive. The plugin looks for it through the launcher's game assets library to know which screen
    # is installed (the Screen setting is a build setting, which a plugin can't read) and runs only that screen's
    # switches. Nothing draws it.
    _mtag = 'rd_scr_' + SCREEN[:4]
    assert len(_mtag) == 11, _mtag
    _mview = f'eaid://ui_package/art/textures/{_mtag}.tif'
    _mrel = OUTP + '/tex/' + _mtag
    files[_mrel + '.head'] = texture.surface_head(8, 8)
    files[_mrel + '.pixels'] = texture.bc7_white(bytes([255]) * 64, 8, 8)
    files[_mrel + '.view'] = texture.view(_mview + '.image')
    textures.append((_mview + '.image', 'GfxSurfaceRes', [_mrel + '.head', _mrel + '.pixels']))
    textures.append((_mview, 'GfxSRVResource', [_mrel + '.view']))

    def box(name, x0, y0, x1, y1, colour, visible=None, layer=None):
        """A box: a quad over the white texture with its colour in the material (1.0.16; a rectangle with a
        colourOverride took one of the ~133 nodes the override reaches)."""
        car_quad(name, white_texture(), (x0, y0, x1, y1), colour, visible, L_PART if layer is None else layer)

    # ---- 2.2.3: the deployment left this lap (the stock wheel's green bar): the game's own ers_deploy_left (0..1,
    # worked out against the lap's limit by the game) plays an animation clip on a holder node, as the stock bar's
    # widget does; the clip is ours (the stock dep_anim clip pins its holder to the stock bar's spot and stretches it
    # sideways; the stock holder stays, the on-screen HUD's ERS dial names it). Ours: the holder at the bar's bottom
    # left, its height 0.001..1 (the bar drops from the top as energy is deployed), a box of the bar's colour in it
    # (material colour: no switch on the nested box). The clip's channels name the holder, as every stock clip's
    # name the node it is on, so the holder's name joins the layout's animation string table (appended: the stock
    # indices stay).
    DEP_NODE, DEP_RES = 'rd_dep_anim', LCD + '/rd_dep_anim?context=animation'
    ANST_RES = LCD + '?context=animstringtable&file=0'
    anst = []  # the string table to ship (bytes), once a bar is built

    def deploy_bar(x0, y0, x1, y1, colour, visible=None, layer=None):
        """The deployment-left bar over (x0, y0, x1, y1), canvas px: full at a lap's start, emptying downwards."""
        src = lcd.node('dep_anim')
        n = copy.deepcopy(src)
        n.set('name', V('str', DEP_NODE))
        n.set('elementId', V('ui32', djb2(DEP_NODE)))
        n.set('children', L())
        n.set('anims', LIST([D([('asset', V('str', DEP_RES))])]))
        lcd.param(n, 'guid', V('str', str(uuid.UUID(int=rng.getrandbits(128), version=4))))
        px, py, pz = X(x0), Y(y1), src.get('position').v[2]
        n.set('position', V('vec3', (px, py, pz, 0.0)))
        n.set('scale', V('vec3', (1.0, 1.0, 1.0, 0.0)))
        lcd._register(n)
        car_quad('rd_dep_bar', white_texture(), (x0, y0, x1, y1), colour, None, L_PART if layer is None else layer,
                 parent=DEP_NODE)
        c = lcd.node('rd_dep_bar')  # its spot from the holder's corner (the holder turns nothing)
        p = list(c.get('position').v)
        p[0], p[1] = p[0] - px, p[1] - py
        c.set('position', V('vec3', tuple(p)))
        tpl.add_group(DEP_NODE + '_group', [DEP_NODE], visible)
        tpl.add_fraction('rd_dep_w', DEP_NODE, 'ers_deploy_left')
        # the string table with the holder's name; the clip: the stock dep_anim's, its channels renamed to it
        st = pkgfmt.read(stock_frags(ANST_RES, 'ACStringTable')[0])
        strs = st.get('strings')
        idx = len(strs)
        strs.append(V('str', DEP_NODE))
        b = bytearray(pkgfmt.assemble(st))
        b[4:8] = b'ANST'  # the type tag the encoder leaves blank
        anst[:] = [bytes(b)]
        temp, syst = stock_frags(LCD + '/dep_anim?context=animation', 'AnimClip')
        ct = pkgfmt.read(temp)
        for pk in ct.get('packets'):
            for ch in pk.get('channels'):
                ch.set('name', V('str', DEP_NODE))
                ch.set('name_index', V('si32', idx))
        tb = bytearray(pkgfmt.assemble(ct))
        tb[4:8] = b'ANIM'
        # key data (stock layout): position times [0], scale times [0, end], position, scale key 0 and 1, rotation
        fl = list(struct.unpack('<20f', syst))
        fl[4], fl[5], fl[6] = px, py, pz
        # empties downwards; 2.2.7: a bar wider than tall (McLaren) empties to the left, as the stock one
        fl[8:14] = [0.001, 1.0, 1.0, 1.0, 1.0, 1.0] if x1 - x0 > y1 - y0 else [1.0, 0.001, 1.0, 1.0, 1.0, 1.0]
        clips[DEP_RES] = (bytes(tb), struct.pack('<20f', *fl))

    # 1.3.11: the backdrop and the SC / red flag tints (the canvas and past it: the layout's -3..3 x -1.75..1.75)
    BACK_BOX = (835 - 3.0 / 0.003066, 471 - 1.75 / 0.003185, 835 + 3.0 / 0.003066, 471 + 1.75 / 0.003185)
    box('rd_backdropq', *BACK_BOX, (6, 6, 8), None, L_BACK)

    # the pop-up box, in the bottom middle cell on both pages: blue for a change (ERS mode, fuel mode, brake bias,
    # differential), amber under a safety car / VSC / formation lap and for a yellow flag, red under a red flag
    # 1.2.24: on the Ferrari pages (no ERS SOC cell) a box in the upper centre, white text (the user's choice)
    POP_F = (485, 200, 1185, 470)
    ROW_F = (135, 590, 1535, 820)  # 1.2.24: the Ferrari pages' banner (their layout has no bottom row)

    def _m(b):
        return tuple(v * 1670 / 1280 for v in b)
    # 1.5.33: every team's own pop-up box and alert bar (the user's request), placed over what its pages need least;
    # each team's copy shows only on its pages (the plugin's per-team switch suffixes). Canvas pixels.
    # 1.5.36: every team's own pop-up box (the setting changes), placed over what its pages need least; the alert bar
    # stays one shared copy at its old size ('t', every team): eleven own bars crashed the wheel screen (1.5.33/34),
    # and the new layouts have no clean place for a bar
    # 1.6.0: every team's pages have the same bottom section (y 561-720 of the mock-ups): the pop-up box and the
    # alert bar both one shared copy there ('t', every team)
    BOTTOM = _m((0, 563, 1280, 720))
    _scj = json.load(open(os.path.join(ROOT, 'screens', SCREEN, 'screen.json'), encoding='utf-8'))
    # 2.0.0: the screen's own pop-up box and alert bar (screen.json popup / alert, mock-up pixels), else these
    TEAM_POPS = {'t': _m(_scj['popup']) if _scj.get('popup') else POP_F}
    ROW_SPOTS = {'t': _m(_scj['alert']) if _scj.get('alert') else BOTTOM}
    # 2.0.1: a screen with its own pop-up / alert / mode switch designs draws them in its own section (below)
    OWN_POP, OWN_ALERT = bool(_scj.get('popup_text')), bool(_scj.get('alert_text'))
    if OWN_POP:
        TEAM_POPS = {}
    for tag, colour in (('blue', (10, 92, 255)), ('amber', (240, 160, 0)), ('red', (215, 0, 0))):
        for suf, pb in TEAM_POPS.items():
            box(f'rd_pop_{tag}_{suf}', *pb, colour, team_leaf(H + f'pop_{tag}', suf), L_POP)
    for tone, colour in (('light', WHITE), ('dark', (10, 10, 10))):
        for suf, pb in TEAM_POPS.items():
            k = min(1.0, (pb[3] - pb[1]) / 270)
            cx, w = (pb[0] + pb[2]) / 2, pb[2] - pb[0] - 30
            text(f'rd_pop_title_{tone}_{suf}', 0, 0, H + 'pop_title', colour, scale=1.25, style='OSD_14_regular',
                 wpx=500, visible=H + f'pop_{tone}', layer=L_POPTEXT,
                 fer=dict(x=cx, y=pb[1] + 92 * k, scale=1.25 * k, wpx=min(1500, w / (1.25 * k)), colour=WHITE, suf=suf))
            text(f'rd_pop_value_{tone}_{suf}', 0, 0, H + 'pop_value', colour, scale=1.0, style='OSD_24_bold', wpx=500,
                 visible=H + f'pop_{tone}', layer=L_POPTEXT,
                 fer=dict(x=cx, y=pb[1] + 232 * k, scale=1.5 * k, wpx=min(1500, w / (1.5 * k)), colour=WHITE, suf=suf))

    # 1.2.13: the bottom row's bars on the 2026 Ferrari. A straight box came out curved there (its screen bends the
    # display, the user's photo: black corners at the top left and right of a bar); each bar gets a Ferrari copy over
    # one picture of the bar drawn against the bend, as the lines and the safety car panel have. The copies take
    # their colour from their material like every box: no colour override.
    from PIL import ImageDraw as _RD
    _row_tex = []

    def row_bar_texture():
        if not _row_tex:
            x0, y0, x1, y1 = 30, 595, 1640, 905
            pts = []
            for (ax, ay), (bx, by) in (((x0, y0), (x1, y0)), ((x1, y0), (x1, y1)), ((x1, y1), (x0, y1)),
                                       ((x0, y1), (x0, y0))):
                n = max(2, int(max(abs(bx - ax), abs(by - ay)) / 8))
                pts += [ferrari(ax + (bx - ax) * u / n, ay + (by - ay) * u / n) for u in range(n)]
            big = Image.new('L', (1672, 944), 0)
            _RD.Draw(big).polygon(pts, fill=255)
            _row_tex.append(overlay_texture('rd_ovl_rowf', big))
        return _row_tex[0]

    def row_box(name, colour, visible):
        """An alert bar: 1.5.33 a copy a team, in its spot (the Ferrari's banner across the lower centre)."""
        for suf, rb in ROW_SPOTS.items():
            box(f'{name}_{suf}', *rb, colour, team_leaf(visible, suf), L_POPTEXT + 1)

    def row_text(name, dbentry, scale, value, visible, dy=0.63, colour=WHITE):
        """An alert bar's text, a copy a team: sized to its bar (1.5.33); 1.6.6: black on the amber bars."""
        for suf, rb in ROW_SPOTS.items():
            k = min(1.0, (rb[3] - rb[1]) / 230)
            w = rb[2] - rb[0] - 40
            text(f'{name}_{suf}', 0, 0, dbentry, colour, scale=1.0, wpx=500, value=value, visible=visible,
                 layer=L_POPTEXT + 2, fer=dict(x=(rb[0] + rb[2]) / 2, y=rb[1] + dy * (rb[3] - rb[1]),
                                               scale=scale * k, wpx=min(1500, w / (scale * k)), colour=colour, suf=suf))

    # under a safety car / VSC, after its full screen: the bottom row turns amber with what is out (SAFETY CAR, VSC,
    # VSC ENDING, SC IN THIS LAP, SLOW DOWN), so gear, speed and the SC delta stay readable above it (1.0.4)
    if _scj.get('sc_bar', True):
        row_box('rd_sc_bar', (255, 205, 0), H + 'sc_bar')
        row_text('rd_sc_bar_text', H + 'sc_bar_text', 1.5, 'SAFETY CAR', H + 'sc_bar', 0.67, colour=(10, 10, 10))

    # race messages across the bottom row (1.0.22: backmarker, pit window, rain, retirements, contact; the ERS SOC
    # cell's pop-up was too narrow for them and stays for setting changes): blue with white text for information,
    # amber with black text for incidents
    if not OWN_ALERT:
        row_box('rd_row_blue', (10, 92, 255), H + 'row_blue')
        row_box('rd_row_amber', (240, 160, 0), H + 'row_amber')
        row_box('rd_row_red', (215, 0, 0), H + 'row_red')  # a puncture (1.1.6)
        row_box('rd_row_white', (235, 235, 240), H + 'row_white')  # 2.0.1: information
        row_box('rd_row_green', (0, 165, 60), H + 'row_green')  # 2.0.1: track clear
        row_text('rd_row_text_l', H + 'row_text', 1.1, '-', H + 'row_light')
        row_text('rd_row_text_d', H + 'row_text', 1.1, '-', H + 'row_dark', colour=(10, 10, 10))

        # the fastest lap of the race (1.0.21): the bottom row purple with the driver and the time for 5 s
        row_box('rd_fl_bar', (150, 60, 225), H + 'fl_bar')
        row_text('rd_fl_text', H + 'fl_text', 1.1, 'FASTEST LAP', H + 'fl_bar')

    # flags over the whole screen (as Wheel Dash had them): red flag, safety car / VSC / formation (amber), yellow,
    # blue flag; black text on amber and yellow, white on red and blue
    L_FULL, L_FULLTEXT = 70, 72
    # 2.2.3: a screen's flag_area (screen.json, mock-up pixels): its flag / penalty / limiter screens drawn there (the
    # McLaren's pop-up panel: full screen flags every second through yellow sectors hid the page), else over it all
    _fa = _scj.get('flag_area')
    FA = tuple(v * 1670 / 1280 for v in _fa) if _fa else (0, 0, 1670, 942)
    FAK = min(1.0, (FA[2] - FA[0]) / 1670, (FA[3] - FA[1]) / 942)  # the writing's scale
    KT, KS = pop_fit.full(FA)  # 2.1.4: the title's and subtitle's scale, from the area's size (1 on a full screen)
    print(f'full screen text: title x{KT}, subtitle x{KS}')

    def fa(x, y):  # a full screen's canvas point placed in the flag area
        return FA[0] + x * (FA[2] - FA[0]) / 1670, FA[1] + y * (FA[3] - FA[1]) / 942
    for tag, colour in (('red', (215, 0, 0)), ('amber', (255, 205, 0)), ('yellow', (250, 225, 0)),
                        ('blue', (20, 100, 255)), ('green', (0, 165, 60)), ('white', (235, 235, 240)),
                        ('chq', (10, 10, 10)), ('black', (2, 2, 2))):
        box(f'rd_full_{tag}', *FA, colour, H + f'full_{tag}', L_FULL)
    # the chequered flag: the squares are one texture (drawn with the car's textures, below), a black band for the
    # text across the middle over them
    box('rd_chq_band', *fa(0, 300), *fa(1670, 680), (10, 10, 10), H + 'full_chq', L_FULL + 2)
    boot_extra = []  # the boot screen's views, materials and bindings (resource, type, [source files])
    L_FULLTEXT = L_FULL + 3  # over the chequered band
    # the boot screen when the player gets the car (3 s): the team's logo on black
    box('rd_boot_bg', 0, 0, 1670, 942, (0, 0, 0), H + 'boot', L_FULL + 5)
    # The team logo: the game's own 2026 team logo set (overrides.team_logos.f1_2026, 272 x 156 a logo, in
    # flow_frontend.erp), copied into the LCD's packages by the launcher (copy-resource: from the player's game,
    # with whatever logos replaced it; nothing of it ships here). One view per slice (an array view of that one
    # slice), a material and binding each (the car's route), one quad each; the plugin shows the player's team's.
    # The slice order is the set's own list in the game's overrides.uidb, read here and written for the plugin.
    # (0.4.15-0.4.19 switched textures with textureOverride, which the LCD ignores in every form.)
    logo_keys = team_logo_keys()
    stock_mat = stock_frags('eaid://ui_package/art/materials/lcd_default.material', 'GfxMaterialRes')[0]
    # Two quads a slice: the copy (rd_logo_s, the game's own set as shipped) underneath, and over it a view of the
    # set by its own name (rd_logo_g), which the game resolves to the loaded one: a logo mod's set when one is in
    # (the launcher's importer writes them into vfx_package/common.erp, which the copy never sees: 0.4.29 showed
    # the stock Cadillac under a Corvette mod), else the game's. A logo card is opaque, so the by-name one covers
    # the copy wherever it resolves.
    for k, key in enumerate(logo_keys):
        for kind, image, layer in (('s', LOGO_IMAGE, L_FULL + 6), ('g', LOGO_SOURCE, L_FULL + 7)):
            tag = f'rd_logo_{kind}{k:02d}'
            view_res = f'eaid://ui_package/art/textures/{tag}.tif'
            mat_res = f'eaid://ui_package/art/osd/materials/steering_lcd_display/{tag}.material'
            emb_res = f'eaid://ui_package/art/osd/components/steering_lcd_display/{tag}.emb?context=default'
            files[f'{OUTP}/tex/{tag}.view'] = texture.view(image, k)
            files[f'{OUTP}/tex/{tag}.material'] = texture.material(stock_mat, view_res, (255, 255, 255))
            files[f'{OUTP}/tex/{tag}.emb'] = texture.binding([('mod_icon_bg', mat_res)])
            boot_extra.append((view_res, 'GfxSRVResource', [f'{OUTP}/tex/{tag}.view']))
            boot_extra.append((mat_res, 'GfxMaterialRes', [f'{OUTP}/tex/{tag}.material']))
            boot_extra.append((emb_res, 'GfxMatBindRes', [f'{OUTP}/tex/{tag}.emb']))
            n = lcd.add_rect(tag, X(385), Y(729), W(900), Y(213) - Y(729), layer=layer, like='mod_1_icon_bg')
            n.get('geoms')[0].set('materialid', V('str', emb_res))
            tpl.add_group(f'{tag}_group', [tag], H + f'boot_s{k}')
    hdr = ['// Written by tools/build_ui.py from the game\'s overrides.uidb: the 2026 team logo set\'s keys in slice',
           '// order (overrides.team_logos.f1_2026). The boot screen shows the slice of the player\'s team.',
           '#pragma once', '', 'inline constexpr const char *kTeamLogoKeys[] = {']
    hdr += [f'    "{key}",' for key in logo_keys] + ['};', '']
    open(os.path.join(ROOT, 'native', 'src', 'team_logos.hpp'), 'w', encoding='utf-8').write('\n'.join(hdr))
    for tone, colour in (('dark', (10, 10, 10)), ('light', WHITE)):
        text(f'rd_full_title_{tone}', *fa(835, 400), H + 'full_title', colour, scale=1.9 * KT, wpx=1500,
             visible=H + f'full_{tone}', layer=L_FULLTEXT)
        # 1.6.6: OSD_24_bold (OSD_14_regular drew NO OVERTAKING white on the safety car's amber: that style
        # ignores the colour override); its size kept
        text(f'rd_full_sub_{tone}', *fa(835, 600), H + 'full_sub', colour, scale=0.95 * KS, wpx=1500,
             visible=H + (f'full_sub_{tone}' if tone == 'dark' else f'full_{tone}'), layer=L_FULLTEXT)
    # 1.6.7: NO OVERTAKING on the amber / yellow screens a black picture (the live subtitle stayed white on the
    # wheel in 1.6.6 although it has the colour override, as the title beside it has)
    _no = Image.new('L', (1672, 944), 0)
    from PIL import ImageFont as _IF
    _f = _IF.truetype(os.path.join(os.environ.get('WINDIR', 'C:/Windows'), 'Fonts', 'bahnschrift.ttf'), 62)
    _f.set_variation_by_name('Bold')
    from PIL import ImageDraw as _ID
    if KS < 1.0:
        _f = _IF.truetype(os.path.join(os.environ.get('WINDIR', 'C:/Windows'), 'Fonts', 'bahnschrift.ttf'),
                          max(20, int(62 * KS)))
        _f.set_variation_by_name('Bold')
    _ID.Draw(_no).text(fa(835, 600), 'NO OVERTAKING', font=_f, fill=255, anchor='ms')
    car_quad('rd_full_noot', overlay_texture('rd_ovl_noot', _no), (0, 0, 1670, 942), (10, 10, 10),
             H + 'full_noot', L_FULLTEXT)

    # the chequered flag's own title and line, lower than the other full screens' (1.0.6: at 400 the title sat
    # against the top squares; the band runs 300-680)
    text('rd_chq_title', *fa(835, 440), H + 'full_title', WHITE, scale=1.9 * KT, wpx=1500, visible=H + 'full_chq_text',
         layer=L_FULLTEXT)
    text('rd_chq_sub', *fa(835, 610), H + 'full_sub', WHITE, scale=1.6 * KS, style='OSD_14_regular', wpx=1500,
         visible=H + 'full_chq_text', layer=L_FULLTEXT)
    # 2.2.9: on a screen with its own flag area (McLaren, Red Bull, the Dash Editor's), the formation lap, retirement,
    # final lap and chequered flag still take the whole screen (the user): their screens again over it all, shown by
    # the fullw_ switches, and a marker texture (rd_fullw0) that tells the plugin they're there
    WHOLE = FA != (0, 0, 1670, 942)
    if WHOLE:
        for tag, colour in (('red', (215, 0, 0)), ('amber', (255, 205, 0)), ('chq', (10, 10, 10)), ('black', (2, 2, 2))):
            box(f'rd_fullw_{tag}', 0, 0, 1670, 942, colour, H + f'fullw_{tag}', L_FULL)
        box('rd_chqw_band', 0, 300, 1670, 680, (10, 10, 10), H + 'fullw_chq', L_FULL + 2)
        for tone, colour in (('dark', (10, 10, 10)), ('light', WHITE)):
            text(f'rd_fullw_title_{tone}', 835, 400, H + 'full_title', colour, scale=1.9, wpx=1500,
                 visible=H + f'fullw_{tone}', layer=L_FULLTEXT)
        text('rd_fullw_sub_light', 835, 600, H + 'full_sub', WHITE, scale=0.95, wpx=1500, visible=H + 'fullw_light',
             layer=L_FULLTEXT)
        text('rd_chqw_title', 835, 440, H + 'full_title', WHITE, scale=1.9, wpx=1500, visible=H + 'fullw_chq_text',
             layer=L_FULLTEXT)
        text('rd_chqw_sub', 835, 610, H + 'full_sub', WHITE, scale=1.6, style='OSD_14_regular', wpx=1500,
             visible=H + 'fullw_chq_text', layer=L_FULLTEXT)
        _wrel = OUTP + '/tex/rd_fullw0'
        _wview = 'eaid://ui_package/art/textures/rd_fullw0.tif'
        files[_wrel + '.head'] = texture.surface_head(8, 8)
        files[_wrel + '.pixels'] = texture.bc7_white(bytes([255]) * 64, 8, 8)
        files[_wrel + '.view'] = texture.view(_wview + '.image')
        textures.append((_wview + '.image', 'GfxSurfaceRes', [_wrel + '.head', _wrel + '.pixels']))
        textures.append((_wview, 'GfxSRVResource', [_wrel + '.view']))

    # the start lights (1.0.21): black over everything, the five lights coming on one by one (the game's start light
    # events), then a green GO (the full screen, from the plugin) at lights out. One circle texture, five quads.
    def circle_texture():
        from PIL import ImageDraw
        tag = 'rd_ovl_cir0'
        view_res = f'eaid://ui_package/art/textures/{tag}.tif'
        image_res = view_res + '.image'
        rel = OUTP + '/tex/' + tag
        size = 128
        disc = Image.new('L', (size * 4, size * 4), 0)
        ImageDraw.Draw(disc).ellipse([8, 8, size * 4 - 9, size * 4 - 9], fill=255)
        disc = disc.resize((size, size), Image.LANCZOS)
        files[rel + '.head'] = texture.surface_head(size, size)
        files[rel + '.pixels'] = texture.bc7_white(disc.tobytes(), size, size)
        files[rel + '.view'] = texture.view(image_res)
        textures.append((image_res, 'GfxSurfaceRes', [rel + '.head', rel + '.pixels']))
        textures.append((view_res, 'GfxSRVResource', [rel + '.view']))
        return view_res
    # 2.1.7: under Spool Up's blue / green screens (its words hide during the lights), so with Spool Up the lights
    # show on blue (charge) or green (full) until lights out; black without it (1.4.11-2.1.6: over Spool Up's screen)
    box('rd_lt_bg', 0, 0, 1670, 942, (0, 0, 0), H + 'lights', L_FULL + 5)
    circle = circle_texture()
    for i in range(5):
        cx = 835 + (i - 2) * 300
        car_quad(f'rd_lt{i + 1}', circle, (cx - 120, 351, cx + 120, 591), (235, 20, 20), H + f'lt{i + 1}', L_FULL + 13)

    # the pit limiter screen's speed: the game's speed text as on the race page (1.1.3)
    for tone, colour in (('dark', (10, 10, 10)), ('light', WHITE)):
        text(f'rd_lim_speed_{tone}', *fa(835, 600), 'speed_str', colour, scale=1.6 * KT, wpx=1500, value='0',
             visible=H + f'lim_{tone}', layer=L_FULLTEXT)

    # the flag strip across the top edge, blinking: yellow (a yellow flag, SC, VSC), blue (blue flag), red (red flag)
    # (one texture a colour with both bars since 1.0.17: two boxes a colour took 3 more of the 512 nodes)
    from PIL import ImageDraw
    bars = Image.new('L', (836, 472), 0)
    dd = ImageDraw.Draw(bars)
    dd.rectangle([15, 4, 819, 14], fill=255)    # canvas 30..1640 x 8..30, halved
    dd.rectangle([15, 456, 819, 466], fill=255)  # canvas 30..1640 x 912..934, halved
    for tag, colour in (('yellow', (250, 210, 0)), ('blue', (20, 110, 255)), ('red', (225, 0, 0))):
        stag = f'rd_ovl_st{tag[0]}0'
        car_quad(f'rd_strip_{tag}', overlay_texture(stag, bars), (0, 0, 1670, 942), colour, H + f'strip_{tag}', L_POP)

    # ---- car page (page 1): the user's top-down car (art/car: white parts on a 1671 x 941 canvas, the mock-up's
    # pixels), each part coloured by its damage (green, amber, red; grey until known), the tyres by their wear, the
    # brakes by their damage; the chassis, cockpit and suspension grey.
    # A part is a copy of the stock 2026 mod icon's quad (mesh slot "mod_icon_bg"), stretched over the part's box
    # and given a material binding (.emb) of its own: that slot -> a copy of the stock lcd_default.material with the
    # part's texture and its colour in me_colour, one per colour (the group widgets only show the right one). The
    # launcher's UI art docs give this route; 0.4.9/0.4.10 switched textures with textureOverride, which the LCD
    # ignored (stretched white boxes).

    from PIL import ImageDraw
    # the chequered flag's squares: 16 x 9, white ones over the black screen (one quad: 0.4.6-0.4.22 drew 72)
    chq = Image.new('L', (836, 472), 0)
    d = ImageDraw.Draw(chq)
    for row in range(9):
        for col in range(16):
            if (row + col) % 2 == 0:
                d.rectangle([round(col * 836 / 16), round(row * 472 / 9), round((col + 1) * 836 / 16) - 1,
                             round((row + 1) * 472 / 9) - 1], fill=255)
    _chq_view = overlay_texture('rd_ovl_chq0', chq)
    car_quad('rd_ovl_chq0', _chq_view, FA, (240, 240, 240), H + 'full_chq', L_FULL + 1)
    if WHOLE:  # 2.2.9: the whole screen's squares (the same picture)
        car_quad('rd_ovl_chqw', _chq_view, (0, 0, 1670, 942), (240, 240, 240), H + 'fullw_chq', L_FULL + 1)

    # bottom to top
    car_fixed('suspension', SUSP, 52)
    for side in ('left', 'right'):
        car_part(f'floor_edge_{side}', 'floor', 53)
        car_part(f'aero_vanes_{side}', 'floor', 54)
        car_part(f'sidepod_{side}', 'side', 54)
        car_part(f'sidepod_inlet_{side}', 'side', 55)
    car_part('engine_cover', 'eng', 55)
    car_part('gearbox', 'gbox', 55)
    car_part('rear_diffuser', 'diff', 55)
    car_fixed('chassis_and_nose', BODY, 55)
    car_fixed('cockpit_halo', BODY, 56)
    car_part('rear_wing', 'rw', 56)
    car_part('front_wing_left', 'fwl', 56)
    car_part('front_wing_right', 'fwr', 56)
    for corner, stem in (('fl', 'front_left'), ('fr', 'front_right'), ('rl', 'rear_left'), ('rr', 'rear_right')):
        car_part(f'tyre_{stem}', f't{corner}', 56)
        car_part(f'brake_{stem}', f'b{corner}', 57)
    # the grey base car: every damage part's shape in one texture (at the canvas's size, then halved), grey, under
    # all the parts; a part's coloured copy covers its own shape once its damage is known
    from PIL import ImageChops
    union = Image.new('L', (1672, 944), 0)
    for stem in part_stems:
        a = Image.open(os.path.join(ROOT, 'art', 'car', stem + '.png')).convert('RGBA').getchannel('A')
        canvas = Image.new('L', (1672, 944), 0)
        canvas.paste(a, (0, 0))
        union = ImageChops.lighter(union, canvas)
    car_view = overlay_texture('rd_ovl_car0', union)
    car_quad('rd_ovl_car0', car_view, sc_car((0, 0, 1670, 942)), PART_N, H + 'p1', 51 + CAR_UP)  # 2.0.0: one copy
    if CAR_BACK:  # 2.3.27
        car_quad('rd_ovl_carb', overlay_texture('rd_ovl_carb', car_shape(os.path.join(ROOT, 'art', 'car'))),
                 sc_car((0, 0, 1670, 942)), tuple(CAR_BACK['colour']), H + 'tp_' + CAR_BACK['pages'], 52)

    LABEL_K = [1.0]
    KM = 1670 / 1280
    from PIL import ImageFont as _FF

    def fp_font(size):
        # the pictures' font (Bahnschrift Bold): the spool screen and the shared pictures
        f = _FF.truetype(os.path.join(os.environ.get('WINDIR', 'C:/Windows'), 'Fonts', 'bahnschrift.ttf'),
                         max(1, int(round(size * LABEL_K[0]))))
        f.set_variation_by_name('Bold')
        return f

    def M(v):
        return v * KM

    # ---- 2.1.0: the classic display (1.5.5's general display, which many players liked), a screen of its own:
    # screen.json "kind": "classic". Its build code is 1.5.5's, taken verbatim by port_classic.py (the bottom row,
    # race page, safety car screen, practice layout, tyres, fuel, the car page's values, the pit page, the line
    # pictures); the pop-ups, alerts, flag screens and car parts are this build's own (the screen's popup / alert
    # spots are the old ones, its car box the whole canvas). Its switches are plain leaves the plugin writes.
    CLASSIC = json.load(open(os.path.join(ROOT, 'screens', SCREEN, 'screen.json'), encoding='utf-8')).get('kind') == 'classic'
    if CLASSIC:
        def split_leaf(visible):  # noqa: F811 (one copy, the plain leaf: built, not the 1.5.6 hidden general copy)
            return visible or H + 'all', None
        from PIL import ImageDraw
        # 1.3.11: the backdrop and the SC / red flag tints (the canvas and past it: the layout's -3..3 x -1.75..1.75)
        box('rd_tint_scq', *BACK_BOX, (70, 54, 0), H + 'tint_sc', L_BACK + 1)
        box('rd_tint_redq', *BACK_BOX, (70, 8, 8), H + 'tint_red', L_BACK + 1)

        # 2.2.3: the ERS bars at the sides (the user's mock-up): the deployment left this lap down the left, the MGU-K
        # deploying (blue, top) / harvesting (red, bottom) down the right. The top section's outer columns narrow to
        # make room (left 30..618 -> 110..618, right 1053..1640 -> 1053..1572, the middle column as it was), on
        # every page, their texts shrunk with them; the bottom row stays.
        SQ_TOP = 584

        def sqx(x):
            if x <= 618:
                return 110 + (x - 30) * (618 - 110) / (618 - 30)
            if x >= 1053:
                return 1053 + (x - 1053) * (1572 - 1053) / (1640 - 1053)
            return x

        def sqk(x):
            return (618 - 110) / (618 - 30) if x < 618 else (1572 - 1053) / (1640 - 1053) if x > 1053 else 1.0

        _text, _box = text, box

        def text(name, px, py, dbentry, colour=WHITE, scale=1.0, wpx=330, **kw):  # noqa: F811 (classic only)
            if py < SQ_TOP:
                k = sqk(px)
                px, scale, wpx = sqx(px), scale * k, wpx * k
            _text(name, px, py, dbentry, colour, scale=scale, wpx=wpx, **kw)

        def box(name, x0, y0, x1, y1, colour, visible=None, layer=None):  # noqa: F811 (classic only)
            if y1 <= SQ_TOP and x0 >= 0:
                x0, x1 = sqx(x0), sqx(x1)
            _box(name, x0, y0, x1, y1, colour, visible, layer)

        # the lines: drawn into textures per group (shared, each page, the badge outline), one straight and one
        # against the Ferrari's bend, instead of a rectangle each (49 rectangles: the LCD holds 512 nodes at most)
        lines = {'sha': [], 'pg0': [], 'pgr': [], 'pgq': [], 'pg1': [], 'pg2': [], 'bdg': []}

        def line(name, x0, y0, x1, y1, page=None, t=10):
            group = 'sha' if page is None else f'pg{page}'
            if max(y0, y1) <= SQ_TOP and not y0 == y1 == SQ_TOP:  # 2.2.3: the top section's (not its bottom edge)
                x0, x1 = sqx(x0), sqx(x1)
            if x1 - x0 >= y1 - y0:
                lines[group].append((x0, y0, x1, y0, t))
            else:
                lines[group].append((x0, y0, x0, y1, t))

        def outline(name, x0, y0, x1, y1, page=None):
            line(f'{name}_t', x0, y0, x1, y0, page, 6)
            line(f'{name}_b', x0, y1, x1, y1, page, 6)
            line(f'{name}_l', x0, y0, x0, y1, page, 6)
            line(f'{name}_r', x1, y0, x1, y1, page, 6)

        # ---- shared: the bottom row's frame, ERS SOC with the mode badge in the middle cell
        # 2.1.3: the lines joined like a grid (each ends on the line it meets), the separator 6 px higher
        line('rd_h_mid', 30, 584, 1640, 584)
        line('rd_v_b1', 596, 584, 596, 905)
        line('rd_v_b2', 1126, 584, 1126, 905)
        # 2.2.3: the ERS bars and their dividers (every page; the dividers as they are, not squeezed)
        lines['sha'] += [(110, 45, 110, 584, 10), (1572, 45, 1572, 584, 10)]
        deploy_bar(30, 40, 102, 578, (48, 102, 197))
        _box('rd_kdep', 1580, 40, 1640, 296, (48, 102, 197), H + 'k_dep')
        _box('rd_khar', 1580, 304, 1640, 578, (225, 40, 40), H + 'k_har')
        label('rd_l_soc', 733, 636, 'ERS SOC', visible=H + 'mid_show')  # 2.1.3: clear of the line
        text('rd_soc_y', 865, 735, H + 'soc', YELLOW, scale=1.6, wpx=420, visible=H + 'soc_ok')
        text('rd_soc_r', 865, 735, H + 'soc', RED, scale=1.6, wpx=420, visible=H + 'soc_low')
        text('rd_soc_b', 865, 735, H + 'soc', BLUE, scale=1.6, wpx=420, visible=H + 'soc_b')
        # the mode badge: OVERTAKE (blue, 2026), STRAIGHT MODE (yellow, 2026), DRS (green ready / yellow open, 2025)
        box('rd_badge_g', 625, 815, 1097, 878, GREEN, H + 'badge_g')
        box('rd_badge_p', 625, 815, 1097, 878, (165, 60, 235), H + 'badge_p')
        lines['bdg'] += [(622, 815, 1100, 815, 6), (622, 878, 1100, 878, 6), (625, 812, 625, 881, 6),
                         (1097, 812, 1097, 881, 6)]  # the badge's grey outline (badge_n)
        text('rd_badge_text_d', 861, 856, H + 'badge_text', (10, 10, 10), scale=1.05, style='OSD_19_bold', wpx=470,
             visible=H + 'badge_dark', layer=L_TEXT + 1)
        text('rd_badge_text_l', 861, 856, H + 'badge_text', WHITE, scale=1.05, style='OSD_19_bold', wpx=470,
             visible=H + 'badge_light', layer=L_TEXT + 1)

        # ---- race page (page 0)
        line('rd_v_t1', 618, 45, 618, 584, 0)
        line('rd_v_t2', 1053, 45, 1053, 584, 0)
        line('rd_h_tl', 30, 300, 618, 300, 0)
        line('rd_v_tl', 297, 300, 297, 584, 0)
        line('rd_h_g', 618, 395, 1053, 395, 0)
        # page 0 has two layouts since 1.0.16: race ('r') and practice / qualifying / time trial ('q'), the same lines
        # but the right column's (the race: the delta over the gaps; qualifying: three sectors evenly spaced)
        line('rd_h_tr1', 1053, 300, 1640, 300, 'r')
        line('rd_h_tr2', 1053, 428, 1640, 428, 'r')
        line('rd_h_tq1', 1053, 218, 1640, 218, 'q')
        line('rd_h_tq2', 1053, 385, 1640, 385, 'q')
        # lap time (running; the finished lap's for 3 s after the line), delta to the reference lap
        label('rd_l_lap_time', 181, 95, 'LAP TIME', page=0, fer='none')
        text('rd_lap_time', 325, 207, H + 'cur', WHITE, scale=1.39, wpx=560, value='-:--.---', page=0, fer='none')
        text('rd_l_delta', 1245, 95, H + 'delta_label', LABEL, style='OSD_14_regular',
             value='PREV LAP', visible=H + 'p0r', scale=1.0, wpx=326, fer='none')
        for tag, colour, vis in (('g', GREEN, 'delta_neg'), ('r', RED, 'delta_pos')):  # no delta: "--.--" in green
            text(f'rd_delta_{tag}', 1330, 207, H + 'delta', colour, scale=1.5, wpx=460, value='--.--',
                 visible=H + vis, fer='none')
        # position, lap
        label('rd_l_pos', 106, 355, 'POS', page=0, fer='none')
        text('rd_pos', 162, 460, H + 'pos', WHITE, scale=1.4, wpx=250, value='-', page=0, fer='none')
        label('rd_l_lap', 385, 355, 'LAP', visible=H + 'p0r', fer='none')
        text('rd_lap', 462, 460, H + 'lap', WHITE, scale=1.25, wpx=300, value='-', visible=H + 'p0r', fer='none')
        # gear, rpm, speed
        label('rd_l_gear', 838, 62, 'GEAR', page=0, fer='none')
        text('rd_gear', 838, 245, H + 'gear', WHITE, scale=0.85, style='OSD_80_bold', wpx=330, value='N', page=0, fer='none')
        # 2.2.5: the game's suggested gear (the training assist), small to the gear's right while it gives one
        text('rd_sgear', 965, 180, H + 'sgear', (230, 30, 30),  # 2.1.1: red, as in the game's HUD
             scale=1.25, wpx=200, value=' ', page=0, fer='none')
        text('rd_rpm', 838, 362, H + 'rpm', WHITE, scale=0.9, style='OSD_24_bold', wpx=330, value='0', page=0, fer='none')  # 2.1.4: the number alone, ~40 % bigger, bold
        # the game's own speed text (the stock speedo's speed_str): km/h or mph as set in the game's options (1.1.3;
        # before, the plugin's own km/h)
        text('rd_speed', 838, 505, 'speed_str', WHITE, scale=1.5, wpx=330, value='0', page=0, fer='none')
        # gaps
        text('rd_l_ahead', 1205, 368, H + 'code_a', LABEL, style='OSD_19_bold', scale=0.9, wpx=240, value='AHEAD',
             visible=H + 'p0r', fer='none')
        text('rd_gap_a', 1480, 368, H + 'gap_a', YELLOW, scale=0.95, wpx=330, value='-', visible=H + 'gap_a_on', fer='none')
        text('rd_l_behind', 1205, 492, H + 'code_b', LABEL, style='OSD_19_bold', scale=0.9, wpx=240, value='BEHIND',
             visible=H + 'p0r', fer='none')
        text('rd_gap_b', 1480, 492, H + 'gap_b', GREEN, scale=0.95, wpx=330, value='-', visible=H + 'gap_b_on', fer='none')

        # ---- the safety car screen (1.2.0, the user's mock-up): while a safety car / VSC is out (after its flag screen),
        # on the race page, the top two rows turn into a yellow panel with black writing: SC / VSC DELTA | GEAR over the
        # speed | EST. PIT EXIT POS; the bottom row stays the race layout's (tyres, ERS SOC with LAP n/total under it
        # in place of the mode badge, fuel). The panel and its words are drawn into textures (quads tinted by their
        # material: no colour override, whose ~128 nodes are nearly all taken), the four values are black game texts.
        # Bahnschrift Bold (Windows) draws the words; the drawn pictures ship, not the font.
        from PIL import ImageDraw as _ID, ImageFont as _IF
        SC_TOP = (116, 22, 1566, 584)  # 2.2.3: between the ERS bars (was 22..1648)
        L_SCY = L_TEXT + 2  # over the race page's texts and lines, under the pop-ups and the full screens

        def sc_font(size):
            f = _IF.truetype(os.path.join(os.environ.get('WINDIR', 'C:/Windows'), 'Fonts', 'bahnschrift.ttf'), size)
            f.set_variation_by_name('Bold')
            return f

        def sc_mask(draw_fn):
            big = Image.new('L', (1672, 944), 0)
            draw_fn(_ID.Draw(big))
            return big.resize((836, 472), Image.LANCZOS)

        def bent_poly(pts, bend):
            out = []
            for (x0, y0), (x1, y1) in zip(pts, pts[1:] + pts[:1]):
                n = max(2, int(max(abs(x1 - x0), abs(y1 - y0)) / 8))
                out += [bend(x0 + (x1 - x0) * u / n, y0 + (y1 - y0) * u / n) for u in range(n)]
            return out

        def sc_panel(bend):
            x0, y0, x1, y1 = SC_TOP
            return sc_mask(lambda d: d.polygon(bent_poly([(x0, y0), (x1, y0), (x1, y1), (x0, y1)], bend), fill=255))

        def sc_words(delta_word, bend):
            def draw(d):
                for word, cx, cy, size in ((delta_word, sqx(324), 118, round(74 * sqk(324))), ('GEAR', 835, 92, 64),
                                           ('EST. PIT EXIT POS', sqx(1346), 118, round(66 * sqk(1346)))):
                    bx, by = bend(cx, cy)
                    d.text((bx, by), word, font=sc_font(size), fill=255, anchor='mm')
                for x0, y0, x1, y1 in ((618, 60, 618, 548), (1053, 60, 1053, 548), (690, 392, 980, 392)):
                    n = max(2, int(max(abs(x1 - x0), abs(y1 - y0)) / 8) + 1)
                    pts = [bend(x0 + (x1 - x0) * u / (n - 1), y0 + (y1 - y0) * u / (n - 1)) for u in range(n)]
                    d.line(pts, fill=255, width=8, joint='curve')
            return sc_mask(draw)

        def sc_screen():
            def straight(x, y):
                return x, y
            for v, bend, vis in (('n', straight, H + 'sc_scr'),):
                tag = f'rd_ovl_scy{v}'
                car_quad(tag, overlay_texture(tag, sc_panel(bend)), (0, 0, 1670, 942), (250, 225, 0), vis, L_SCY)
            for kind, word in (('s', 'SC DELTA'), ('v', 'VSC DELTA')):
                for v, bend, vis in (('n', straight, H + f'sc_lbl_{kind}'),):
                    tag = f'rd_ovl_sc{kind}{v}'
                    car_quad(tag, overlay_texture(tag, sc_words(word, bend)), (0, 0, 1670, 942), (12, 12, 12), vis,
                             L_SCY + 1)
            BLACK = (10, 10, 10)
            DEFAULT_FER[0] = 'none'
            vis = H + 'sc_scr'
            text('rd_scd_v', 324, 352, H + 'scd', BLACK, scale=0.62, style='OSD_80_bold', wpx=560, value='-', visible=vis,
                 layer=L_SCY + 1)
            text('rd_scd_gear', 835, 290, H + 'gear', BLACK, scale=0.85, style='OSD_80_bold', wpx=330, value='N',
                 visible=vis, layer=L_SCY + 1)
            text('rd_scd_spd', 838, 488, 'speed_str', BLACK, scale=1.5, wpx=330, value='0', visible=vis, layer=L_SCY + 1)
            text('rd_scd_pit', 1346, 352, H + 'pitnow', BLACK, scale=0.62, style='OSD_80_bold', wpx=560, value='-',
                 visible=vis, layer=L_SCY + 1)
            # under the ERS SOC, where the mode badge is: the lap
            text('rd_sc_lap', 861, 856, H + 'sc_lap', WHITE, scale=1.05, style='OSD_19_bold', wpx=470, value='-',
                 visible=vis, layer=L_TEXT + 1)

        sc_screen()
        DEFAULT_FER[0] = None

        # practice / qualifying / time trial (1.0.16, the user's mock-up): sector times on the right (purple the best of
        # every car, green the player's best, yellow neither), the delta to the best lap under the lap time where the
        # race has LAP n/total, and the session's time left where the race has the fuel margin
        PURPLE = (175, 85, 245)
        for k, sy in ((1, 140), (2, 300), (3, 465)):
            text(f'rd_l_s{k}', 1133, sy, H + 'none', WHITE, style='OSD_19_bold', scale=1.4, wpx=200, value=f'S{k}',
                 visible=H + 'p0q', fer='none')
            for tag, colour in (('p', PURPLE), ('g', GREEN), ('y', YELLOW)):
                text(f'rd_s{k}_{tag}', 1405, sy + 10, H + f's{k}', colour, scale=1.4, wpx=400, value='-',
                     visible=H + f's{k}_{tag}', fer='none')
        label('rd_l_qd', 430, 355, 'TO PB', visible=H + 'p0q', fer='none')
        for tag, colour, vis in (('g', GREEN, 'qd_neg'), ('r', RED, 'qd_pos')):  # no best lap: "--.--" in green
            text(f'rd_qd_{tag}', 455, 460, H + 'qdelta', colour, scale=1.05, wpx=290, value='--.--', visible=H + vis, fer='none')
        text('rd_l_sess', 1383, 636, H + 'sess_label', LABEL, style='OSD_14_regular', value='TIME LEFT', wpx=460,
             visible=H + 'p0q', fer='none')
        text('rd_sess', 1383, 765, H + 'sess_left', WHITE, scale=1.7, wpx=330, value='--:--', visible=H + 'p0q', fer='none')
        # tyres: a box each, the corner and its temperature: blue cold / green / red hot from the game's packets,
        # else the game's own formatted temperature (white)
        # bigger since 0.4.34 (the degree sign was hard to read): the boxes fill the bottom left cell. White since 1.0:
        # the compound windows are a guide's guess until the launcher exposes the game's own (1.10), see tyre_window
        for corner, x0, y0, x1, y1 in (('fl', 36, 592, 310, 742), ('fr', 322, 592, 590, 742),
                                       ('rl', 36, 752, 310, 900), ('rr', 322, 752, 590, 900)):
            outline(f'rd_tbox_{corner}', x0, y0, x1, y1, 0)
            cx, cy = (x0 + x1) / 2, (y0 + y1) / 2 + 12  # centred, no corner label; 12 px low (1.0.3: it touched the top line)
            fcx, fcy = {'fl': (1115, 262), 'fr': (1335, 262), 'rl': (1115, 410), 'rr': (1335, 410)}[corner]
            # 2.1.2: the cell in the MFD's colour for the tyre (the plugin's tc_<corner>_<band>), the number black on
            # it, white with no band yet
            for bt, bcol in (('b', (60, 140, 255)), ('g', (67, 202, 0)), ('l', (160, 225, 40)), ('y', (245, 220, 40)),
                             ('a', (250, 175, 30)), ('o', (245, 115, 30)), ('r', (225, 40, 40))):
                box(f'rd_tc_{corner}{bt}', x0 + 4, y0 + 4, x1 - 4, y1 - 4, bcol, H + f'tc_{corner}_{bt}', L_BACK + 3)
            text(f'rd_t_{corner}', cx, cy, H + f't_{corner}', WHITE, scale=1.55, style='OSD_19_bold', wpx=200,
                 value='--', visible=H + f'tc_{corner}_n', fer='none')
            text(f'rd_tk_{corner}', cx, cy, H + f't_{corner}', (10, 10, 12), scale=1.55, style='OSD_19_bold', wpx=200,
                 value='--', visible=H + f'tc_{corner}_k', fer='none')
        # fuel margin (the game's packets), else the game's own value; white (1.0)
        label('rd_l_fuel', 1267, 636, 'FUEL', visible=H + 'p0r', fer='none')
        text('rd_fuel', 1390, 765, 'laps_of_fuel_format', WHITE, scale=1.7, wpx=330, value='-', visible=H + 'fuel_game', fer='none')
        text('rd_fuel_g', 1390, 765, H + 'fuel', WHITE, scale=1.7, wpx=330, value='-', visible=H + 'fuel_ok', fer='none')
        # the margin shared over the laps left (1.0.21): what can be spent (+) or must be saved (-) each lap
        text('rd_fuel_pl', 1390, 862, H + 'fuel_pl', WHITE, style='OSD_14_regular', wpx=330, value='-',
             visible=H + 'fuel_pl_on', fer='none')

        # bottom left: fuel mode | differential; bottom right: brake bias
        DEFAULT_FER[0] = 'none'  # 1.2.22: the car and pit pages' values: the Ferrari draws its own
        line('rd_v_cb', 330, 584, 330, 905, 1)
        label('rd_l_mix', 180, 678, 'FUEL MODE', page=1)
        text('rd_mix', 170, 785, H + 'mix', WHITE, scale=1.35, wpx=280, value='-', page=1)
        label('rd_l_diff', 465, 678, 'DIFF', page=1)
        text('rd_diff', 470, 785, H + 'diff', WHITE, scale=1.35, wpx=260, value='-', page=1)
        label('rd_l_bbal', 1383, 640, 'BRAKE BIAS', page=1)
        text('rd_bbal', 1383, 765, H + 'bbal', WHITE, scale=1.8, wpx=300, value='-', page=1)
        label('rd_l_bbal_front', 1383, 862, 'FRONT', page=1)
        # brake temperatures in the space beside the car: the rears left of it, the fronts right (the nose points right;
        # the car's left side is up)
        # 2.2.3: placed between the ERS bars and the car (x 276..1393), not squeezed: 80 % of their old size
        for corner, cx, ly in (('rl', 195, 150), ('rr', 195, 380), ('fl', 1480, 150), ('fr', 1480, 380)):
            _text(f'rd_l_bt_{corner}', cx, ly, H + 'none', LABEL, style='OSD_14_regular', value=f'{corner.upper()} BRAKE',
                  wpx=326 * 0.8, scale=0.8, page=1)
            _text(f'rd_bt_{corner}', cx, ly + 75, H + f'bt_{corner}', WHITE, scale=1.1 * 0.8, wpx=230 * 0.8, value='-',
                  page=1)

        # ---- pit page (page 2), the user's mock-up: pit window | current tyres; rejoin position | front wing damage;
        # bottom left the tyre wear, bottom right the last pit stop's time. (The mock-up's next tyres, downforce level
        # and wing repair are the MFD's pit plan, which nothing outside the MFD can read.)
        line('rd_p2_v', 835, 45, 835, 584, 2)
        line('rd_p2_h', 30, 323, 1640, 323, 2)
        label('rd_l_pw', 250, 62, 'PIT WINDOW', page=2)
        label('rd_l_pw_laps', 440, 122, 'LAPS', page=2)
        text('rd_pw_w', 440, 225, H + 'pw', WHITE, scale=1.8, wpx=620, value='-', visible=H + 'pw_n')
        text('rd_pw_g', 440, 225, H + 'pw', GREEN, scale=1.8, wpx=620, value='-', visible=H + 'pw_g')
        label('rd_l_tyre', 1075, 62, 'CURRENT TYRES', page=2)
        for tag, colour in (('s', (245, 45, 45)), ('m', (250, 225, 0)), ('h', WHITE), ('i', (60, 200, 80)),
                            ('w', (40, 120, 255))):  # unknown: "-" in the hard's white copy
            text(f'rd_tyre_{tag}', 1240, 190, H + 'tyre', colour, scale=1.6, wpx=760, value='-', visible=H + f'ty_{tag}')
        text('rd_tyre_age', 1240, 282, H + 'tyre_age', WHITE, style='OSD_19_bold', wpx=600, value='-', page=2)
        label('rd_l_rejoin', 290, 368, 'REJOIN POSITION', page=2)
        text('rd_rejoin', 290, 475, H + 'rejoin', WHITE, scale=1.8, wpx=400, value='-', page=2)
        # the cars you'd come out between (1.2.2): the one ahead / the one behind
        label('rd_l_rejoin_b', 640, 420, 'BETWEEN', page=2)
        text('rd_rejoin_cars', 640, 490, H + 'rejoin_cars', WHITE, scale=1.15, style='OSD_19_bold', wpx=360, value='-',
             page=2)
        label('rd_l_wing', 1110, 368, 'FRONT WING DAMAGE', page=2)
        label('rd_l_wing_lr', 1240, 418, 'LEFT / RIGHT', page=2, colour=GREY)
        for tag, colour in (('g', GREEN), ('a', AMBER), ('r', RED)):  # unknown: "-" in green
            text(f'rd_wing_{tag}', 1240, 500, H + 'wing', colour, scale=1.3, wpx=760, value='-', visible=H + f'wing_{tag}')
        # tyre wear: a box per corner, the % coloured by the wear limits in the settings
        for corner, x0, y0, x1, y1 in (('fl', 36, 592, 310, 742), ('fr', 322, 592, 590, 742),
                                       ('rl', 36, 752, 310, 900), ('rr', 322, 752, 590, 900)):
            outline(f'rd_wbox_{corner}', x0, y0, x1, y1, 2)
            cx, cy = (x0 + x1) / 2, (y0 + y1) / 2 + 12  # as the race page's tyre temperatures: centred, no label
            for tag, colour in (('g', GREEN), ('a', YELLOW), ('r', RED)):  # unknown: "--" in green
                text(f'rd_w{tag}_{corner}', cx, cy, H + f'w_{corner}', colour, scale=1.55, style='OSD_19_bold',
                     wpx=200, value='--', visible=H + f'w{tag}_{corner}')
        # the last pit stop's time stationary
        label('rd_l_pst', 1383, 640, 'PIT STOP TIME', page=2)
        text('rd_pst', 1360, 765, H + 'pst', WHITE, scale=1.7, wpx=330, value='-', page=2)
        label('rd_l_pst_s', 1590, 800, 's', page=2, scale=1.4, visible=H + 'pst_on')
        DEFAULT_FER[0] = None

        def draw_lines(segs, bend):
            """An 836 x 472 alpha picture of line segments (x0, y0, x1, y1, width; canvas px), each point moved by bend:
            drawn at the canvas's size and halved (smooth edges)."""
            big = Image.new('L', (1672, 944), 0)
            d2 = ImageDraw.Draw(big)
            for x0, y0, x1, y1, t in segs:
                n = max(2, int(max(abs(x1 - x0), abs(y1 - y0)) / 8) + 1)
                pts = [bend(x0 + (x1 - x0) * u / (n - 1), y0 + (y1 - y0) * u / (n - 1)) for u in range(n)]
                d2.line(pts, fill=255, width=max(2, round(t)), joint='curve')
            return big.resize((836, 472), Image.LANCZOS)

        def straight(x, y):
            return x, y

        # page 0's lines: the shared ones in each of its two layouts (one texture each, not three)
        lines['pgr'] = lines['pg0'] + lines['pgr']
        lines['pgq'] = lines['pg0'] + lines['pgq']
        lines['pg0'] = []
        for group, segs in lines.items():
            if not segs:
                continue
            vis = {'sha': None, 'pg0': H + 'p0', 'pgr': H + 'p0r', 'pgq': H + 'p0q', 'pg1': H + 'p1', 'pg2': H + 'p2',
                   'bdg': H + 'badge_n'}[group]
            colour = (150, 150, 158) if group == 'bdg' else LINE
            # page 0's give way to the Ferrari's own page 0 (their _n copy); the rest show on every car (1.2.20)
            vis_n = vis or H + 'all'
            for v, bend, vv in (('n', straight, vis_n),):
                tag = f'rd_ln_{group}_{v}'
                car_quad(tag, overlay_texture(tag, draw_lines(segs, bend)), (0, 0, 1670, 942), colour, vv, L_SHAPE)

        DEFAULT_FER[0] = None
        text, box = _text, _box  # 2.2.3: the shared pop-ups, flags, ... as they were

    # ---- 2.0.0: the chosen screen (one a build: screens/<id>/screen.json and its pictures; the Screen setting picks
    # which build's files the launcher installs, so the game only ever loads one screen). Its five pages r q s d p:
    # a picture each (every white / grey label, line and unlit battery piece; a dark picture for the writing on light
    # boxes), its boxes (static, or switched: the sectors, the last sector, the fuel and delta boxes, the straight
    # mode), its values (the plugin's shared leaves) and its battery. Switches the plugin sets (tp_page): tp_<pages>
    # (which pages a widget shows on), tp<page>_s<n>_<y|g|p>, tp<page>_ls_<y|g|p>, tp<page>_fu_<g|r|n>,
    # tp<page>_dl_<g|r|n>, tp<page>_md_<p|n>, tp<copy>_seg / _sob (the battery, blue in the overtake zone).
    SC_DIR = os.path.join(ROOT, 'screens', SCREEN)
    SC = json.load(open(os.path.join(SC_DIR, 'screen.json'), encoding='utf-8'))
    # 2.1.3: the pop-up and alert text sizes from their boxes (pop_fit.py), not screen.json's numbers
    if SC.get('popup_text') or SC.get('alert_text'):
        SC = pop_fit.fit(SC)
        _pt, _at = SC.get('popup_text') or {}, SC.get('alert_text') or {}
        print('pop-up text sizes: title %s / %s, value %s / %s; alert %s / %s' % (
            _pt.get('title', {}).get('cap'), _pt.get('title', {}).get('cap_small'), _pt.get('value', {}).get('cap'),
            _pt.get('value', {}).get('cap_small'), _at.get('l1', {}).get('cap'), _at.get('l1', {}).get('cap_small')))
    tp_combos = set()

    TP_ST = 'rqsdept'  # 2.0.1: race, practice, race under a SC, car, car under a SC, pit, pit under a SC
    TP_ALL = TP_ST + 'xyuv'  # 2.3.30: red flag pages: race, practice, car, pit (the Mercedes's)

    def tp_vis(states):
        states = ''.join(c for c in TP_ALL if c in states)
        tp_combos.add(states)
        return H + f'tp_{states}'

    # 2.0.10 test: the game's own smaller bold styles (text_styles.uits), so small text is drawn near its native size
    # instead of OSD_24_bold shrunk to ~0.36 (assumed: OSD_<n> is n/24 of OSD_24's size at the same scale)
    NATIVE_BOLD = (14, 17, 19, 24, 26, 28, 30, 34, 44, 52, 68, 76)

    def tp_text(name, x, y, leaf, vis, cap, align, style, colour, layer=None, value=''):
        size = cap / (0.88 if style == 'OSD_80_bold' else 1.1)
        if style == 'auto_bold':  # the nearest native bold style at or above the size wanted
            want = size * 24 / 34
            n = next((k for k in NATIVE_BOLD if k >= want), NATIVE_BOLD[-1])
            style = f'OSD_{n}_bold'
            scale = size / (34.0 * n / 24)
        else:
            scale = M(size) / 250.0 if style == 'OSD_80_bold' else size / 34.0
        # 2.0.3: no text past scale 1.9, the largest that ever loaded (the flag titles): 2.0.2's pop-ups at 3.6-4.25
        # made the game abort building the wheel screen (as 1.5.33's big team pop-up texts did)
        scale = min(scale, TEXT_SCALE_MAX)
        lw = W(900)
        left = centred(X(M(x)), lw, scale) if align == 'centre' else X(M(x))
        lcd.add_text(name, 'speedo_value', left, Y(M(y)), width=lw, layer=L_TEXT if layer is None else layer, style=style,
                     halign=None if align == 'centre' else 'left')
        if scale != 1.0:
            lcd.move(name, sx=scale, sy=scale)
        # 2.0.12: a leaf starting with # is a game path, bound as it is (the MFD probe); others are the plugin's
        # 2.2.1: '@name' is the game's own value of the wheel screen (speed_str, speed_unit: as the stock speedo reads
        # them, following the game's units setting)
        db = leaf if leaf and leaf.startswith('#') else leaf[1:] if leaf and leaf.startswith('@') else H + (leaf or 'none')
        tpl.add_label(f'{name}_w', name, db, value=value, colour=colour, visible=vis,
                      loc=db in ('speed_unit',))  # 2.2.3: the game's unit is a language key (LNG_UNIT_...)

    def tp_box(name, rect, colour, vis, layer):
        x0, y0, x1, y1 = rect
        car_quad(name, white_texture(), (M(x0), M(y0), M(x1), M(y1)), colour, vis, layer)

    TP_INK = tuple(SC.get('ink') or (16, 16, 20))
    tp_nseg = {}
    pages = [dict(p, page=st) for st, p in SC['pages'].items()]
    allp = ''.join(p['page'] for p in pages)
    if CAR_BACK:
        tp_vis(CAR_BACK['pages'])  # its own switch, in the list below
    if pages:
        # 2.3.27: a page may have a background of its own (the Mercedes's yellow safety car pages): one box a colour
        bgs = {}
        for p in pages:
            bgs.setdefault(tuple(p['bg']), []).append(p['page'])
        for i, (c, sts) in enumerate(bgs.items()):
            tp_box('rd_tp_bg' + (str(i) if i else ''), (0, 0, 1280, 720), c, tp_vis(''.join(sts)), L_BACK + 1)
    # the values: one widget for the pages that have it in the same place
    vals = {}
    sw_vals = []
    for p in pages:
        for v in p['values']:
            if v.get('switch'):  # 2.0.1: its colour switched by the plugin: a copy a colour, on its page
                sw_vals.append((p['page'], v))
                continue
            col = TP_INK if v['dark'] else (tuple(v['colour']) if v.get('colour') else None)
            k = (v['leaf'], round(v['x']), v['y'], v['cap'], v['align'], v['style'], col)
            vals.setdefault(k, set()).add(p['page'])
    for i, (k, sts) in enumerate(sorted(vals.items(), key=lambda kv: (kv[0][2], kv[0][1]))):
        leaf, x, y, cap, align, style, col = k
        tp_text(f'rd_tp_v{i:02d}', x, y, leaf, tp_vis(sts), cap, align, style, col)
    # 2.2.7: a switch value at one place on every page ('all_pages': the Ferrari's battery %) is one copy a colour,
    # on a page-agnostic leaf (tp_<switch>_<colour>): a copy a page took the coloured widgets past the limit
    _shared = {}
    for st, v in sw_vals:
        if v.get('all_pages'):
            _shared.setdefault((v['switch'], v['leaf'], round(v['x']), v['y'], v['cap'], v['align'], v['style']), v)
    for i, (k, v) in enumerate(_shared.items()):
        for t, col in v['colours'].items():
            tp_text(f'rd_tp_sw{i:02d}{t}', v['x'], v['y'], v['leaf'], H + f"tp_{v['switch']}_{t}", v['cap'],
                    v['align'], v['style'], tuple(col) if col else None)
    sw_vals = [(st, v) for st, v in sw_vals if not v.get('all_pages')]
    # 2.2.8: a switch value in the same place on several pages (the Ferrari's tyre temperatures, its fuel) is one copy
    # a colour for those pages, on tp<pages>_<switch>_<colour> (the plugin copies the showing page's
    # tp<page>_<switch>_<colour> to it: tp_shared.hpp): a copy a page spent the coloured widgets
    _grp = {}
    for st, v in sw_vals:
        k = (v['switch'], v['leaf'], round(v['x'], 1), v['y'], v['cap'], v['align'], v['style'],
             json.dumps(v['colours'], sort_keys=True))
        _grp.setdefault(k, []).append((st, v))
    sw_vals = []
    for i, (k, lst) in enumerate(_grp.items()):
        if len(lst) == 1:
            sw_vals += lst
            continue
        v = lst[0][1]
        combo = ''.join(c for c in TP_ALL if c in {st for st, _ in lst})
        for t, col in v['colours'].items():
            tp_text(f'rd_tp_g{i:02d}{t}', v['x'], v['y'], v['leaf'], H + f"tp{combo}_{v['switch']}_{t}", v['cap'],
                    v['align'], v['style'], tuple(col) if col else None)
            TP_SHARED.append([combo, v['switch'], t])
    for i, (st, v) in enumerate(sw_vals):
        for t, col in v['colours'].items():
            tp_text(f'rd_tp{st}_w{i:02d}{t}', v['x'], v['y'], v['leaf'], H + f"tp{st}_{v['switch']}_{t}", v['cap'],
                    v['align'], v['style'], tuple(col) if col else None)
    # 2.0.1: the labels, live text (no longer in the pictures): one widget for the pages that have it in one place
    labs = {}
    for p in pages:
        for lb in p.get('labels', []):
            # 2.0.5 crash test: the small grey / coloured labels in the pictures (page names, STRAIGHT stay live)
            if SC.get('test_no_labels') and lb.get('colour') not in (None, 'ink'):
                continue
            c = lb.get('colour')
            col = TP_INK if c == 'ink' else (tuple(c) if c else None)
            k = (lb['text'], round(lb['x']), lb['y'], lb['cap'], lb.get('align', 'left'), col)
            labs.setdefault(k, set()).add(p['page'])
    # 2.0.6: "labels_as_pictures": the small grey / coloured labels drawn into a picture per page and colour (live, they
    # pushed the wheel screen past a limit the game doesn't name: 2.0.2-2.0.5 aborted building it; the same labels as
    # pictures loaded, 2.0.5 Test E). The white page names and dark STRAIGHT stay live text.
    pic_labs = {}
    if SC.get('labels_as_pictures'):
        for k in list(labs):
            if k[5] is not None and k[5] != TP_INK:
                pic_labs[k] = labs.pop(k)
    for i, (k, sts) in enumerate(sorted(labs.items(), key=lambda kv: (kv[0][2], kv[0][1]))):
        text_, x, y, cap, align, col = k
        tp_text(f'rd_tp_l{i:02d}', x, y, None, tp_vis(sts), cap, align,
                'auto_bold' if SC.get('native_label_styles') else 'OSD_24_bold', col, value=text_)
    if pic_labs:
        from PIL import ImageDraw as _LD, ImageFont as _LF
        _lf = {}

        def lab_font(px):
            px = max(6, int(round(px)))
            if px not in _lf:
                f = _LF.truetype(os.path.join(os.environ.get('WINDIR', 'C:/Windows'), 'Fonts', 'bahnschrift.ttf'), px)
                f.set_variation_by_name('Bold')
                _lf[px] = f
            return _lf[px]
        # a picture per (colour, page set): the labels of that colour shown on exactly those pages
        groups = {}
        for k, sts in pic_labs.items():
            groups.setdefault((k[5], ''.join(c for c in TP_ALL if c in sts)), []).append(k)
        for gi, ((col, sts), ks) in enumerate(sorted(groups.items(), key=lambda g: (g[0][1], g[0][0]))):
            img = Image.new('L', (1672, 944), 0)
            d = _LD.Draw(img)
            for text_, x, y, cap, align, _c in ks:
                # the live label's size: the game's OSD_24_bold draws ~1.1 x the cap asked; Bahnschrift's caps ~0.7 em
                f = lab_font(M(cap * 1.1 / 0.7))
                d.text((M(x), M(y)), text_, font=f, fill=255, anchor='ms' if align == 'centre' else 'ls')
            tag = f'rd_ovl_lb{gi:02d}'
            car_quad(f'rd_tp_lp{gi:02d}', overlay_texture(tag, img), (0, 0, 1670, 942), col, tp_vis(sts), L_SHAPE + 4)
    boxes = {}
    for p in pages:
        for b in p['boxes']:
            if b['role'] in ('static', 'band'):
                boxes.setdefault((tuple(b['rect']), tuple(b['colour']), b.get('layer', L_BACK + 2)), set()).add(p['page'])
    for i, ((rect, colour, layer), sts) in enumerate(sorted(boxes.items())):  # 2.2.4: a box may set its layer
        tp_box(f'rd_tp_b{i:02d}', rect, colour, tp_vis(sts), layer)

    # 2.2.4: a cell with rounded corners (screen.json "round": the radius, mock-up px): one texture a cell's spot,
    # shared by its colours
    _round = {}

    def cell_box(name, rect, colour, vis, layer, radius):
        if not radius:
            tp_box(name, rect, colour, vis, layer)
            return
        key = (tuple(rect), radius)
        if key not in _round:
            # 2.0.4: the corner rule the Dash Editor's converter and the launcher helper use (layout_to_screen.rounded_box:
            # a pixel is in when its centre is inside the corner's circle), not PIL's rounded_rectangle, so the helper's
            # Rust build draws the same pixels
            import layout_to_screen
            img = Image.new('L', (1672, 944), 0)
            x0, y0, x1, y1 = (M(v) for v in rect)
            layout_to_screen.rounded_box(img, x0, y0, x1, y1, M(radius), 255)
            _round[key] = overlay_texture(f'rd_ovl_r{len(_round):03d}', img)
        car_quad(name, _round[key], (0, 0, 1670, 942), colour, vis, layer)
    for p in pages:
        st = p['page']
        pal = {'g': (36, 120, 58), 'p': (100, 60, 160), 'y': (150, 122, 32)}
        for r in p['boxes']:
            c = r['colour']
            if r['role'].startswith('sector') or r['role'] == 'lastsec':
                if c[1] > c[0] and c[1] > c[2]:
                    pal['g'] = tuple(c)
                elif c[2] > c[1] and c[0] > c[1]:
                    pal['p'] = tuple(c)
                elif c[0] > c[2] and c[1] > c[2]:
                    pal['y'] = tuple(c)
        # 2.2.7: a screen's own sector colours (the Ferrari's purple box left the green / yellow at the dark defaults)
        for t, colour in SC.get('sector_colours', {}).items():
            pal[t] = tuple(colour)
        for j, r in enumerate(p['boxes']):
            role, rect, c = r['role'], r['rect'], tuple(r['colour'])
            if role.startswith('sector') or role == 'lastsec':
                n = 'ls' if role == 'lastsec' else 's' + role[-1]
                for t, colour in pal.items():
                    tp_box(f'rd_tp{st}_{n}{t}', rect, colour, H + f'tp{st}_{n}_{t}', L_BACK + 3)
            elif role in ('fuel', 'delta'):
                tg = 'fu' if role == 'fuel' else 'dl'
                bright = max(c) > 180  # 2.0.1: a bright box (black text) gets bright red / grey
                for t, colour in (('g', c), ('r', (235, 50, 45) if bright else (150, 44, 40)),
                                  ('n', tuple(r['none']) if r.get('none') else  # 2.3.27: its own with no delta
                                   (255, 255, 255) if bright else (58, 60, 66))):  # 2.0.11: white with no delta
                    tp_box(f'rd_tp{st}_{tg}{t}', rect, colour, H + f'tp{st}_{tg}_{t}', L_BACK + 3)
            elif role == 'mode':
                # 2.0.1: purple while straight mode is active, the screen's own colour (rect's colour) otherwise
                for t, colour in (('p', tuple(r.get('active', (150, 60, 225)))), ('n', c)):
                    tp_box(f'rd_tp{st}_md{t}{j}', rect, colour, H + f'tp{st}_md_{t}', L_BACK + 3)
            elif role == 'ot':  # 2.0.2: the Dash Editor's overtake light: off / available / on
                for t, colour in (('n', r.get('off', c)), ('a', r.get('avail', (22, 63, 143))), ('o', r.get('on', (40, 123, 255)))):
                    cell_box(f'rd_tp{st}_ot{t}{j}', rect, tuple(colour), H + f'tp{st}_ot_{t}', r.get('layer', L_BACK + 3),
                             r.get('round'))
            elif role == 'pedal':  # 2.3.11: the throttle / brake light
                for t, colour in (('n', r.get('off', (30, 30, 34))), ('t', c), ('b', r.get('brake', (225, 40, 40)))):
                    cell_box(f'rd_tp{st}_pd{t}{j}', rect, tuple(colour), H + f'tp{st}_pd_{t}', r.get('layer', L_BACK + 3),
                             r.get('round'))
            elif role == 'wband':  # 2.2.0: a tyre wear's cell in its band's colour (the wear limits in the settings)
                for t, colour in (('g', r.get('green', (82, 184, 73))), ('a', (245, 175, 30)), ('r', (225, 40, 40))):
                    cell_box(f'rd_tp{st}_{r["switch"]}{t}', rect, tuple(colour), H + f'tp{st}_{r["switch"]}_{t}',
                             r.get('layer', L_BACK + 3), r.get('round'))
            elif role == 'tband':  # 2.0.15: a tyre temperature's cell in the MFD's colour for it (the plugin's band)
                for t, colour in (('b', (60, 140, 255)), ('g', (67, 202, 0)), ('l', (160, 225, 40)),
                                  ('y', (245, 220, 40)), ('a', (250, 175, 30)), ('o', (245, 115, 30)),
                                  ('r', (225, 40, 40))):
                    cell_box(f'rd_tp{st}_{r["switch"]}{t}', rect, colour, H + f'tp{st}_{r["switch"]}_{t}',
                             r.get('layer', L_BACK + 3), r.get('round'))
            elif role == 'tyre':  # 2.0.1: the next tyres' compound colour
                for t, colour in (('s', (230, 40, 40)), ('m', c), ('h', (235, 235, 238)), ('i', (60, 190, 60)),
                                  ('w', (40, 110, 255)), ('n', (90, 90, 98))):
                    tp_box(f'rd_tp{st}_ty{t}{j}', rect, colour, H + f'tp{st}_ty_{t}', L_BACK + 3)
        a = Image.open(os.path.join(SC_DIR, p['pic'])).convert('L').resize((836, 472), Image.LANCZOS)
        a = a.point(lambda v: 0 if v < 12 else v)
        car_quad(f'rd_tp{st}_pic', overlay_texture(f'rd_ovl_tp{st}a', a), (0, 0, 1670, 942), (255, 255, 255),
                 tp_vis(st), L_SHAPE + 3)
        if p.get('ink'):
            k = Image.open(os.path.join(SC_DIR, p['ink'])).convert('L').resize((836, 472), Image.LANCZOS)
            car_quad(f'rd_tp{st}_ink', overlay_texture(f'rd_ovl_tp{st}k', k), (0, 0, 1670, 942), TP_INK,
                     tp_vis(st), L_SHAPE + 5)
    # 2.0.12 test: the MFD probe (screen.json "mfd_probe"): texts bound straight to the game's MFD view model, to see
    # which path carries the MFD's tyre values on the wheel and whether they update with the MFD closed
    for i, pr in enumerate(SC.get('mfd_probe', [])):
        tp_text(f'rd_mfdp{i:02d}', pr['x'], pr['y'], pr['path'], tp_vis(pr.get('pages', 'rsde')), pr['cap'], 'centre',
                'OSD_24_bold', None, value='-')
    # 2.0.1: the MGU-K deploying / harvesting boxes (the plugin's k_dep / k_har), one copy for every page
    kb = {}
    for p in pages:
        for b in p['boxes']:
            if b['role'] in ('kdep', 'khar'):
                kb[(b['role'], tuple(b['rect']), tuple(b['colour']))] = 1
    for i, (role, rect, colour) in enumerate(sorted(kb)):
        tp_box(f'rd_tp_k{i}', rect, colour, H + ('k_dep' if role == 'kdep' else 'k_har'), L_BACK + 3)
    # 2.2.6: the deployment left this lap (role 'deploy', the game's ers_deploy_left), one bar for every page (the
    # first one's spot: every page has it in the same place)
    dep = [b for p in pages for b in p['boxes'] if b['role'] == 'deploy']
    if dep:
        r = dep[0]['rect']
        # 2.2.10: on its pages only when it isn't on all of them (a Dash Editor layout's)
        dsts = ''.join(p['page'] for p in pages if any(b['role'] == 'deploy' for b in p['boxes']))
        dvis = None if set(dsts) >= set(TP_ST) else tp_vis(dsts)
        deploy_bar(M(r[0]), M(r[1]), M(r[2]), M(r[3]), tuple(dep[0]['colour']), dvis, L_BACK + 3)
    # 2.0.1: the screen's own pop-ups (screen.json): the setting change (popup + popup_text: title over value), the
    # alert (alert + alert_text: two lines, l1 / l2 from the plugin's row_l1 / row_l2; one line for the fastest lap)
    # and the mode switch (mode_switch: MODE | SC / VSC over the safety car / VSC flag screen)
    def own_text(name, spec, leaf, vis, colour, layer, value=''):
        tp_text(name, spec['x'], spec['y'], leaf, vis, spec['cap'], 'centre', 'OSD_24_bold', colour, layer, value)
    if OWN_POP:
        pr, pt = SC['popup'], SC['popup_text']
        # 2.1.2: a pop-up over part of the screen with its value beside the box (the Red Bull's): popup_back is
        # the area it blanks, drawn under the box
        pb = SC.get('popup_back')
        for tag, colour in SC.get('popup_colours', {}).items():  # 2.0.5: only the colours listed
            if pb:
                tp_box(f'rd_pop_bk_{tag}', pb['rect'], tuple(pb['colour']), H + f'pop_{tag}', L_POP - 1)
            tp_box(f'rd_pop_{tag}', pr, tuple(colour), H + f'pop_{tag}', L_POP)
        # 2.0.5: only the tones the screen's pop-ups use (the plugin's are blue / red: white text), and one size
        # unless the spec gives a small one (fewer texts: 2.0.2-2.0.4's full set crashed with the live labels)
        for tone, colour in (('light', None), ('dark', TP_INK)):
            if tone not in SC.get('popup_tones', ['light', 'dark']):
                continue
            for part, leaf, t in (('title', 'pop_title', 't'), ('value', 'pop_value', 'v')):
                sp0 = pt[part]
                sizes = (('b', ''), ('s', '_small')) if 'cap_small' in sp0 else (('', None),)
                for sz, k in sizes:
                    sp = dict(x=sp0['x'], y=sp0.get('y' + k, sp0['y']), cap=sp0.get('cap' + k, sp0['cap'])) if k is not None else sp0
                    vis = H + (f'pop_{tone}_{t}{sz}' if k is not None else f'pop_{tone}')
                    # 2.1.2: a part's own colour (the Red Bull's black title in its white box, yellow value beside it)
                    pc = sp0.get('colour')
                    pc = TP_INK if pc == 'ink' else tuple(pc) if pc else colour
                    own_text(f'rd_pop_{part}_{tone}{sz}', sp, leaf, vis, pc, L_POPTEXT)
        # 2.3.25: a brake bias change as its number alone over its own box (the Mercedes's: black on orange, no title).
        # In the gear's style: the only one that draws this big (OSD_24_bold stops at cap 71)
        bp = SC.get('popup_bbal')
        if bp:
            tp_box('rd_pop_bbal', bp['rect'], tuple(bp['colour']), H + 'pop_bbal', L_POP)
            tp_text('rd_pop_bbal_v', bp['x'], bp['y'], 'pop_bbal_v', H + 'pop_bbal', bp['cap'], 'centre', 'OSD_80_bold',
                    TP_INK, L_POPTEXT)
    if OWN_ALERT:
        ar, at = SC['alert'], SC['alert_text']
        for tag, colour in SC.get('alert_colours', {}).items():
            tp_box(f'rd_row_{tag}', ar, tuple(colour), H + f'row_{tag}', L_POPTEXT + 1)
        tp_box('rd_fl_bar', ar, (150, 60, 225), H + 'fl_bar', L_POPTEXT + 1)
        for tone, colour in (('light', None), ('dark', TP_INK)):
            for ln in ('l1', 'l2'):
                sp0 = at[ln]
                sizes = (('b', ''), ('s', '_small')) if 'cap_small' in sp0 else (('', None),)
                for sz, k in sizes:
                    sp = dict(x=sp0['x'], y=sp0.get('y' + k, sp0['y']), cap=sp0.get('cap' + k, sp0['cap'])) if k is not None else sp0
                    vis = H + (f'row_{tone}_{sz}' if k is not None else f'row_{tone}')
                    own_text(f'rd_row_{ln}_{tone}{sz}', sp, 'row_' + ln, vis, colour, L_POPTEXT + 2)
        # 2.2.3: two lines (FASTEST LAP / the driver and the time), sized to fit the panel
        _w = (ar[2] - ar[0]) - 60
        _cap = min(60, _w / (12 * 1.15 * 1.045))
        for _n, _ln in (('fl_l1', 'l1'), ('fl_l2', 'l2')):
            _sp = at[_ln]
            own_text(f'rd_{_n}', dict(x=_sp['x'], y=_sp.get('y_small', _sp['y']), cap=_cap), _n, H + 'fl_bar', None,
                     L_POPTEXT + 2)
    if SC.get('mode_switch'):
        ms = SC['mode_switch']
        tp_box('rd_mode_l', ms['left'], tuple(ms['left_colour']), H + 'full_mode', L_FULL + 4)
        for t, colour in (('y', ms['right_colour']), ('r', ms.get('red', (215, 0, 0))),
                          ('g', ms.get('green', (67, 202, 0)))):
            tp_box(f'rd_mode_r{t}', ms['right'], tuple(colour), H + f'full_mode_{t}', L_FULL + 4)
        own_text('rd_mode_label', ms['label'], None, H + 'full_mode', None, L_FULL + 5, value=ms['label']['text'])
        mv = ms['value']
        small = dict(x=mv['x'], y=mv.get('y_small', mv['y']), cap=mv.get('cap_small', mv['cap']))
        own_text('rd_mode_value_l', mv, 'full_mode_val', H + 'full_mode_light', None, L_FULL + 5)
        if 'cap_small' in mv:
            own_text('rd_mode_value_db', mv, 'full_mode_val', H + 'full_mode_dark_b', TP_INK, L_FULL + 5)
            own_text('rd_mode_value_ds', small, 'full_mode_val', H + 'full_mode_dark_s', TP_INK, L_FULL + 5)
        else:  # 2.0.5: one size
            own_text('rd_mode_value_d', mv, 'full_mode_val', H + 'full_mode_dark', TP_INK, L_FULL + 5)
    # the battery: a copy a page (its segments switched by tp<page>_seg<i>; the whole budget is this screen's)
    # 2.2.0: any number of bars a page: the battery ("kind": "soc", the default; blue in the overtake zone) and the
    # fuel gauge ("kind": "fuel", tp<page>_f<pp>)
    for p in pages:
        st = p['page']
        for bar in p['bars']:
            n = len(bar['segs'])
            fuel = bar.get('kind') == 'fuel'
            for i, r in enumerate(bar['segs']):  # [0] at the bottom / left; lit from i * 100 / n %
                pp = i * 100 // n
                if fuel:
                    tp_box(f'rd_tp{st}_f{pp:02d}', r, tuple(bar['lit']), H + f'tp{st}_f{pp:02d}', L_BACK + 4)
                    continue
                tp_box(f'rd_tp{st}_b{pp:02d}', r, tuple(bar['lit']), H + f'tp{st}_b{pp:02d}', L_BACK + 4)
                tp_box(f'rd_tp{st}_o{pp:02d}', r, tuple(bar.get('ot') or (40, 110, 255)), H + f'tp{st}_o{pp:02d}', L_BACK + 4)  # 2.0.2: its own overtake colour
    # the switch lists the plugin reads (written per build; the plugin is the same for every screen, so they hold
    # every combination a screen may use: the five pages' subsets, and the battery copies by page)
    import itertools
    combos = sorted({''.join(c) for n in range(1, 8) for c in itertools.combinations(TP_ST, n)})
    hdr = ['// Written by tools/build_ui.py: every page set a screen\'s widgets may show on (tp_<pages>), 2.0.0.',
           '#pragma once', '', 'inline constexpr const char *kTpCombos[] = {']
    hdr += [f'    "{c}",' for c in combos] + ['};', '']
    open(os.path.join(ROOT, 'native', 'src', 'tp_combos.hpp'), 'w', encoding='utf-8').write('\n'.join(hdr))

    # ---- 1.4.11: Spool Up (nick.grid-start-2026): while its turbo spool gauge is up (its Pre-Start and the lights),
    # a full blue screen says CHARGE TURBO; green with TURBO FULL once Spool Up says full. Spool Up's own HUD values
    # switch it (view_model_data.hud_spool_gauge / _full); without Spool Up they are never set. It covers the boot
    # screen; the start lights draw over it (1.4.10's bar was hidden behind both). Steady: a flash needs a switch
    # the plugin sets, and the plugin can't read Spool Up's values.
    SPV = '#view_model_data.hud_spool_'
    SPOOL_WORD_Y = 190  # 2.1.8: above the start lights (351-591); helper/selftest/make_assets.py draws the same
    car_quad('rd_spool_blue', white_texture(), (0, 0, 1670, 942), (25, 80, 215), SPV + 'gauge', L_FULL + 8)
    car_quad('rd_spool_green', white_texture(), (0, 0, 1670, 942), (30, 150, 65), SPV + 'full', L_FULL + 10)
    # 2.1.8: the words over the start lights (centred they sat behind them, and the lights show on Spool Up's blue /
    # green since 2.1.7). 2.1.7 put them under a parent hidden during the lights: in game a child's own switch did
    # nothing (only the top-level node's group works), so they showed on every page.
    for tag, word, vis, layer in (('c', 'CHARGE TURBO', 'gauge', L_FULL + 9), ('f', 'TURBO FULL', 'full', L_FULL + 11)):
        img = Image.new('L', (1672, 944), 0)
        ImageDraw.Draw(img).text((835, SPOOL_WORD_Y), word, font=fp_font(170), fill=255, anchor='mm')
        car_quad(f'rd_spool_{tag}', overlay_texture(f'rd_ovl_sp{tag}0', img),
                 (0, 0, 1670, 942), (250, 250, 252), SPV + vis, layer)

    os.makedirs(os.path.join(ROOT, OUTP, 'clips'), exist_ok=True)
    os.makedirs(os.path.join(ROOT, 'ui', 'tex'), exist_ok=True)
    strip_stock(lcd, tpl, shared_stock_elements(lcd))
    order_widgets(tpl)
    order_nodes(lcd, tpl)
    group_nodes(lcd, tpl)
    archive_check(lcd.encode(), tpl.encode())  # before anything is written: a refused layout never reaches ui/
    # written after order_nodes (1.0.19): until 1.0.18 it was written before, so the coloured nodes never came first
    # in the game's file and every colour past about node 113 of the creation order showed white (the gaps, the
    # sector times, the pit page's)
    open(os.path.join(ROOT, OUTP, 'lcd_display.idf'), 'wb').write(lcd.encode())
    open(os.path.join(ROOT, OUTP, 'race_assets_f1.ui'), 'wb').write(tpl.encode())
    for rel, data in files.items():
        open(os.path.join(ROOT, rel), 'wb').write(data)
    if anst:  # 2.2.3: the animation string table with the deployment bar holder's name
        open(os.path.join(ROOT, OUTP, 'lcd_anim_strings.anst'), 'wb').write(anst[0])
    for res, (temp, syst) in clips.items():
        stem = res.split('/')[-1].split('?')[0]
        open(os.path.join(ROOT, OUTP, 'clips', stem + '.temp'), 'wb').write(temp)
        open(os.path.join(ROOT, OUTP, 'clips', stem + '.syst'), 'wb').write(syst)
    # 1.3.8: ui/clips keeps only this build's clips (a test build's would otherwise be packed with the next one)
    keep = {res.split('/')[-1].split('?')[0] for res in clips}
    for f in os.listdir(os.path.join(ROOT, OUTP, 'clips')):
        if f.rsplit('.', 1)[0] not in keep:
            os.remove(os.path.join(ROOT, OUTP, 'clips', f))
    ops = []
    for pkg in PKGS:
        ops.append({'op': 'replace-resource', 'erp': pkg, 'resource': LCD, 'source': f'{OUTP}/lcd_display.idf'})
        ops.append({'op': 'replace-resource', 'erp': pkg, 'resource': TPL, 'source': f'{OUTP}/race_assets_f1.ui'})
        if anst:
            ops.append({'op': 'replace-resource', 'erp': pkg, 'resource': ANST_RES,
                        'source': f'{OUTP}/lcd_anim_strings.anst'})
        for res in clips:
            stem = res.split('/')[-1].split('?')[0]
            ops.append({'op': 'add-resource', 'erp': pkg, 'resource': res, 'type': 'AnimClip',
                        'sources': [f'{OUTP}/clips/{stem}.temp', f'{OUTP}/clips/{stem}.syst']})
        # the team logo set, copied from the player's game (before the views on it)
        ops.append({'op': 'copy-resource', 'erp': pkg, 'from_erp': LOGO_FROM, 'resource': LOGO_SOURCE,
                    'as': LOGO_IMAGE})
        # the car: textures (image, view), materials, material bindings, each after a stock resource of its type
        for res, rtype, sources in textures + materials + bindings + boot_extra:
            ops.append({'op': 'add-resource', 'erp': pkg, 'resource': res, 'type': rtype, 'sources': sources})
    # 1.2.20: the 2026 Ferrari's wheel screen mapped straight (tools/ferrari_screen.py): its texture coordinates
    import ferrari_screen
    os.makedirs(os.path.join(ROOT, 'erp'), exist_ok=True)
    open(os.path.join(ROOT, 'erp', 'ferrari_screen_vb9.bin'), 'wb').write(ferrari_screen.screen_buffer(GAME))
    # 1.4.4: both behind the ferrari_screen setting: each replaces a whole buffer of the stock model, which a mod
    # that replaces the Ferrari's model (another vertex count) can't take
    ops.append({'op': 'replace-resource', 'when': {'ferrari_screen': 'on'}, 'erp': ferrari_screen.REL,
                'resource': ferrari_screen.VB_UV, 'fragment': 1, 'source': 'erp/ferrari_screen_vb9.bin'})
    # 1.3.2: and the 2025 Ferrari's (taller, its own band), so the team pages show on it as on the 2026 car
    open(os.path.join(ROOT, 'erp', 'ferrari25_screen_vb3.bin'), 'wb').write(ferrari_screen.screen_buffer(GAME, '2025'))
    c25 = ferrari_screen.CARS['2025']
    ops.append({'op': 'replace-resource', 'when': {'ferrari_screen': 'on'}, 'erp': c25['rel'],
                'resource': c25['idf'] + 'lod=all&vb=3', 'fragment': 1, 'source': 'erp/ferrari25_screen_vb3.bin'})
    json.dump({'schema_version': 1, 'ops': ops}, open(os.path.join(ROOT, OUTP, 'ops.json'), 'w'), indent=2)
    json.dump(TP_SHARED, open(os.path.join(ROOT, OUTP, 'tp_shared.json'), 'w'))  # 2.2.8: for the plugin (build_all)
    # 2.3.30: the page sets with a red flag page in them: the plugin's fixed list has only the other pages' sets
    red_sets = sorted(c for c in tp_combos if set(c) - set(TP_ST))
    if red_sets:
        json.dump(red_sets, open(os.path.join(ROOT, OUTP, 'tp_sets.json'), 'w'))
    # 1.2.15: ui/tex keeps only what an op uses (earlier builds left renumbered car part pictures behind, which were
    # packed with every release: 85 files the upload check flagged as unused)
    used = {src for op in ops for src in op.get('sources', [op.get('source')]) if src}
    tex = os.path.join(ROOT, OUTP, 'tex')
    stale = [n for n in os.listdir(tex) if OUTP + '/tex/' + n not in used]
    for n in stale:
        os.remove(os.path.join(tex, n))
    print(f'ui/tex: {len(stale)} unused file(s) removed')
    # sanity: both files read back
    pkgfmt.read(lcd.encode())
    # the LCD's node budget (2026-11-24 limit tests): 512 was never the limit (0.4.22's blank at 520 had another
    # cause). 4,096 nodes without widgets drew fine; 770 nodes / 701 widgets drew fine; 1,470 / 1,401 drew but
    # flashed with the game's own screen (a soft per-frame draw limit). 770 is the tested safe budget. Colour
    # overrides still reach only the first ~128 nodes (see order_nodes).
    # 2026-11-25: 2,405 nodes with 1,880 hidden (an 11-team test) drew fine: hidden ones are nearly free, what is
    # visible at once is what costs (1,470 visible flashed)
    # 1.3.9 (the user's choice): the cap raised to the 4,096-node pad test (hidden shapes drew fine); real
    # layouts with widgets past 2,405 are tested by each build in game
    # 1.4.7: real layouts have a limit after all: 2,626 nodes (1.4.5 / 1.4.6) made the game abort creating the wheel
    # screen every time, 2,610 loaded (the pad test's shapes had no widgets). Kept well under it.
    LCD_MAX_NODES = 2450
    # 2.0.3: text scale and scaled width within what has loaded (scale 1.9, 4.6 x 1.9 wide): past them the game
    # aborted building the wheel screen (2.0.2: scale 4.25, 11.7 wide)
    for n in lcd.nodes():
        prm = {e.get('name').v: e.get('value') for e in (n.get('params') or [])}
        if 'style' in prm and n.get('name').v.startswith('rd_'):
            sc = n.get('scale').v[0]
            bw = prm['boxWidth'].v if 'boxWidth' in prm else 0.0
            if sc > TEXT_SCALE_MAX + 0.01 or bw * sc > 4.6 * TEXT_SCALE_MAX + 0.01:
                raise SystemExit(f"text {n.get('name').v}: scale {sc:.2f}, {bw * sc:.2f} wide scaled: past what loaded")
    # 1.5.34: text boxes no wider than 4.6 layout units (1,500 canvas px): 1.5.33's team pop-up texts reached 7.8
    # and the game aborted building the wheel screen every time; no build before went past 4.6
    for n in lcd.nodes():
        for e in (n.get('params') or []):
            try:
                if e.get('name').v == 'boxWidth' and e.get('value').v > 4.61:
                    raise SystemExit(f"text {n.get('name').v} is {e.get('value').v:.2f} wide: past 4.6 the game aborted (1.5.33)")
            except AttributeError:
                pass
    n_nodes = len(lcd.scene0.get('nodeidlookup'))
    print(f'lcd nodes: {n_nodes} of {LCD_MAX_NODES}')
    if n_nodes > LCD_MAX_NODES and not pad_to:
        raise SystemExit(f'the LCD layout has {n_nodes} nodes: past the tested {LCD_MAX_NODES} the display may '
                         "flash with the game's own screen")
    # 1.4.6: the materials an archive. 1.4.5's 322 made the game abort creating the wheel screen (every time); 309
    # loaded. Kept under 300 so a new layout can't drift back to the edge unnoticed.
    MAX_MATERIALS = 300
    n_mat = sum(1 for o in ops if o.get('type') == 'GfxMaterialRes') // len(PKGS)
    print(f'materials: {n_mat} an archive of {MAX_MATERIALS} (322 crashed, 309 loaded)')
    if n_mat > MAX_MATERIALS:
        raise SystemExit(f'{n_mat} materials an archive: past {MAX_MATERIALS} (the game aborted at 322); '
                         'share box colours or cut pictures')
    pkgfmt.read(tpl.encode())
    print(f'wrote {OUTP}: lcd_display.idf, race_assets_f1.ui, ops.json')


if __name__ == '__main__':
    main()
