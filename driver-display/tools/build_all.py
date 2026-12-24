"""2.0.0: build every released screen (screens/<id>/screen.json with "release": true, in SCREENS order) with
build_ui.py, then join their launcher ops into erp/driver_display.json: a screen's ops apply only when the Screen
setting (swofty.json option "screen", binds db) is that screen, so the game loads one screen. The Ferrari wheel
screen fix ops (the car model, not a screen) are kept once. 2.0.6: the helper sends these ops at Play (the Screen
choice and the Ferrari fix are on the Driver Display page); ui/screens.json lists the screens for the page.

usage: python tools/build_all.py [game folder]"""
import json, os, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# the order the setting lists them in; a screen is built only when its screen.json says "release": true
SCREENS = ['ferrari', 'classic', 'mclaren', 'tribute', 'elementtest', 'f26edit', 'mercedes', 'red_bull', 'aston_martin', 'williams', 'audi', 'haas', 'alpine',
           'cadillac', 'racing_bulls',
           ]


def main():
    built = []
    for sid in SCREENS:
        path = os.path.join(ROOT, 'screens', sid, 'screen.json')
        if not os.path.exists(path):
            continue
        sc = json.load(open(path, encoding='utf-8'))
        if not sc.get('release'):
            print(f'{sid}: draft, not built')
            continue
        os.makedirs(os.path.join(ROOT, 'ui', sid, 'tex'), exist_ok=True)
        os.makedirs(os.path.join(ROOT, 'ui', sid, 'clips'), exist_ok=True)
        print(f'---- {sid}')
        r = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'build_ui.py')] + sys.argv[1:],
                           env=dict(os.environ, DD_SCREEN=sid))
        if r.returncode:
            raise SystemExit(f'{sid}: build failed')
        built.append((sid, sc.get('label', sid)))
    if not built:
        raise SystemExit('no screen has "release": true in its screen.json')
    ops, shared = [], set()
    for sid, _ in built:
        for op in json.load(open(os.path.join(ROOT, 'ui', sid, 'ops.json')))['ops']:
            when = dict(op.get('when') or {})
            if 'ferrari_screen' in when:  # the car model's fix: once, whichever screen
                key = (op['erp'], op['resource'])
                if key in shared:
                    continue
                shared.add(key)
            else:
                when['screen'] = sid
            op = dict(op, when=when)
            ops.append(op)
    # 2.1.1: the screens the plugin can find by their marker (rd_scr_<first 4 letters>), written for the plugin
    hdr = ['// Written by tools/build_all.py: the released screens and their marker textures (2.1.1). The plugin looks',
           '// for each marker to know which screen the launcher installed.', '#pragma once', '',
           'struct ScreenMarker {', '    const char *id, *kind, *uri;', '};', 'inline constexpr ScreenMarker kScreens[] = {']
    for sid, _ in built:
        kind = json.load(open(os.path.join(ROOT, 'screens', sid, 'screen.json'), encoding='utf-8')).get('kind', 'grid')
        hdr.append(f'    {{"{sid}", "{kind}", "eaid://ui_package/art/textures/rd_scr_{sid[:4]}.tif"}},')
    # 2.0.4: the custom screen, built at Play by the launcher helper from a Dash Editor layout (helper/): no ops here
    hdr.append('    {"custom", "grid", "eaid://ui_package/art/textures/rd_scr_cust.tif"},')
    hdr += ['};', '']
    open(os.path.join(ROOT, 'native', 'src', 'screens.hpp'), 'w', encoding='utf-8').write(chr(10).join(hdr))
    # 2.2.8: every screen's shared switch copies (tp<pages>_<switch>_<colour>), for the plugin to switch
    sh = set()
    for sid, _ in built:
        sp = os.path.join(ROOT, 'ui', sid, 'tp_shared.json')
        if os.path.exists(sp):
            sh |= {tuple(e) for e in json.load(open(sp))}
    hdr = ['// Written by tools/build_all.py (2.2.8): the switch copies a screen shares across pages: on while one of',
           '// those pages shows and its own copy (tp<page>_<switch>_<colour>) is on.', '#pragma once', '',
           'struct TpShared {', '    const char *pages, *sw, *c;', '};',
           'inline constexpr TpShared kTpShared[] = {']
    hdr += [f'    {{"{a}", "{b}", "{c}"}},' for a, b, c in sorted(sh)] + ['    {"", "", ""},', '};', '']
    # 2.3.30: the page sets with a red flag page in them (tp_<pages>), from the screens that have such pages
    sets = set()
    for sid, _ in built:
        sp = os.path.join(ROOT, 'ui', sid, 'tp_sets.json')
        if os.path.exists(sp):
            sets |= set(json.load(open(sp)))
    hdr += ['inline constexpr const char *kTpSets[] = {'] + [f'    "{c}",' for c in sorted(sets)] + ['    "",', '};', '']
    open(os.path.join(ROOT, 'native', 'src', 'tp_shared.hpp'), 'w', encoding='utf-8').write(chr(10).join(hdr))
    json.dump({'schema_version': 1, 'ops': ops}, open(os.path.join(ROOT, 'erp', 'driver_display.json'), 'w'), indent=2)
    # 2.0.6: the Screen choice is on the Driver Display page (the helper), not in the addon settings: the helper
    # reads this list (id, label, the race page preview) and sends the chosen screen's ops at Play
    import shutil
    listing = []
    for sid, label in built:
        sc = json.load(open(os.path.join(ROOT, 'screens', sid, 'screen.json'), encoding='utf-8'))
        e = {'id': sid, 'label': label, 'test': bool(sc.get('test'))}
        src = os.path.join(ROOT, 'screens', sid, 'preview.png')
        if os.path.exists(src):
            shutil.copyfile(src, os.path.join(ROOT, 'ui', sid, 'preview.png'))
            e['preview'] = f'ui/{sid}/preview.png'
        listing.append(e)
    json.dump({'screens': listing}, open(os.path.join(ROOT, 'ui', 'screens.json'), 'w', encoding='utf-8'), indent=1)
    print(f'screens: {", ".join(s for s, _ in built)}; {len(ops)} ops in erp/driver_display.json')


main()
