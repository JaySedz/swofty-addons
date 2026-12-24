# Builds a trophy pack: the ready game resources of one or more trophies, for the Immersive Trophies engine to pair
# with tracks. A pack is a folder with pack.json and one folder a trophy; the engine finds it in its own addon
# (pack/) and in any enabled addon (immersive-trophies/), so a track addon can ship the trophy for its own track.
#
#   python tools/build_pack.py <trophies.json> <pack folder>
#
# trophies.json (paths are relative to it):
#   { "trophies": [ { "id": "trophy_hockenheim",          a trophy type: "trophy_" and a-z, 0-9 or _, unique
#                     "name": "German GP",                 shown in the launcher
#                     "donor": "trophy_closed_a",          the stock trophy whose model layout it takes (default);
#                                                          closed_a and modern_a hold 65,535 vertices a model
#                     "grip": "trophy_modern_b",           the stock trophy whose winner's hand pose it gets
#                                                          (default: the donor; "none": no hand pose, as Monaco)
#                     "source": "models/hockenheim.obj",   an OBJ, or "<game archive>.erp:<model name part>"
#                     "height": "grip",                    metres, or the grip trophy's height (default)
#                     "materials": { ... },                as in the README's "Your own textures"
#                     "tracks": ["hockenheim"],            track codes it goes to unless the player picks another
#                     "rotate": 180,                        optional: degrees about the vertical axis
#                     "constructor": "2nd",                 optional: the constructors' trophy is the 2nd (or 3rd)
#                                                          place one instead of the winner's; "podium": the
#                                                          second_source model with its maps without a suffix
#                     "second_source": "models/x_podium.obj",  optional: the 2nd and 3rd place trophy, an OBJ
#                                                          modelled at the same scale as source (with
#                                                          "second_materials" as "materials")
#                     "second_height": 0.35,               optional: that model's height in metres; without it,
#                                                          it is scaled as the winner's trophy is
#                     A map <name>_2nd.png / <name>_3rd.png next to any of a material's maps (colour, normal,
#                     metallic, roughness, ao, surface) gives that place its own version of that map; the maps
#                     without one are the winner's textures, shared.
#                     "preview": "models/hockenheim.png" } ] }   optional: a picture for the launcher's menu
#
# Run it with the game closed: it reads the game's stock podium archive.
import copy
import json
import os
import re
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import materials  # noqa: E402
import newtype  # noqa: E402
import trophy  # noqa: E402

PACK_SCHEMA = 1
MARKER = '.building'


PLACES = ('2nd', '3rd')
MAP_KEYS = ('colour', 'normal', 'surface', 'metallic', 'roughness', 'ao')  # metallic/roughness/ao pack into surface


def rotate(g, deg):
    import numpy as np
    r = np.radians(deg)
    m = np.array([[np.cos(r), 0, np.sin(r)], [0, 1, 0], [-np.sin(r), 0, np.cos(r)]])
    g.pos = g.pos @ m.T
    if getattr(g, 'nrm', None) is not None:
        g.nrm = g.nrm @ m.T
    if getattr(g, 'tan', None) is not None:
        g.tan = np.concatenate([g.tan[:, :3] @ m.T, g.tan[:, 3:]], 1)


def by_place(g, variants, second=None, constructor='1st'):
    """One Geometry whose objects are the donor's four place nodes, so build_slot gives each its own geometry and
    materials: the winner's and the constructors' trophy are g; 2nd and 3rd are the second model (its vertices after
    g's) or g again, with each slot's 2nd/3rd colour variant where there is one. Slot names get @2nd/@3rd for variants.
    """
    import numpy as np
    out = trophy.Geometry()
    parts = [x for _, sl in g.objects for x in sl]
    mats = dict(g.materials)
    pieces = [g]
    if second:
        g2, var2 = second
        base_v = len(g.pos)
        parts2 = [(slot, tri + base_v) for _, sl in g2.objects for slot, tri in sl]
        for slot in {s for s, _ in parts2}:
            if slot in mats and mats[slot] != g2.materials.get(slot):
                raise SystemExit(f'second_source material {slot!r} has the winner model\'s name; rename it')
        mats.update(g2.materials)
        pieces.append(g2)
    else:
        parts2, var2 = parts, variants

    def placed(place):
        out_parts = []
        for slot, tri in parts2:
            v = var2.get(slot, {}).get(place)
            if v:
                mats[f'{slot}@{place}'] = v
                out_parts.append((f'{slot}@{place}', tri))
            else:
                out_parts.append((slot, tri))
        return out_parts

    def col(x):
        return x.col if x.col is not None else np.full((len(x.pos), 4), (255, 255, 255, 0), np.uint8)

    out.pos = np.concatenate([x.pos for x in pieces])
    out.nrm = np.concatenate([x.nrm for x in pieces])
    out.tan = np.concatenate([x.tan for x in pieces])
    out.uv0 = np.concatenate([x.uv0 for x in pieces])
    out.uv1 = np.concatenate([x.uv1 for x in pieces])
    out.col = None if all(x.col is None for x in pieces) else np.concatenate([col(x) for x in pieces])
    # the constructors' trophy is the winner's, unless "constructor" names 2nd or 3rd (one gold trophy, as Silverstone's)
    # "podium": the second model with its own maps, no place suffix (Spa: a gold one, its 2nd place one silver)
    eng = parts if constructor == '1st' else parts2 if constructor == 'podium' else placed(constructor)
    out.objects = [('trophy_1st', parts), ('trophy_ENG', eng), ('trophy_2nd', placed('2nd')),
                   ('trophy_3rd', placed('3rd'))]
    out.materials = mats
    return out


def main():
    import numpy as np
    if len(sys.argv) != 3:
        raise SystemExit(__doc__ if __doc__ else 'build_pack.py <trophies.json> <pack folder>')
    cfg_path, out = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    base = os.path.dirname(cfg_path)
    cfg = json.load(open(cfg_path, encoding='utf-8'))
    podium = trophy.Archive(trophy.stock_check(trophy.PODIUM))
    stock = newtype.stock_types(podium)
    if os.path.isdir(out):
        mine = any(os.path.exists(os.path.join(out, f)) for f in ('pack.json', MARKER))  # a build, done or cut short
        if mine or not os.listdir(out):
            shutil.rmtree(out)
        else:
            raise SystemExit(f'{out} is not empty and holds no pack.json; pick an empty folder')
    os.makedirs(out)
    open(os.path.join(out, MARKER), 'w').write('a trophy pack being built by tools/build_pack.py\n')

    def rel(p):
        return os.path.relpath(p, out).replace('\\', '/')

    pack, ids = [], set()
    for t in cfg['trophies']:
        tid, donor_name = t['id'], t.get('donor', 'trophy_closed_a')
        grip = t.get('grip', donor_name)
        newtype.check_name(tid, stock)
        if donor_name == 'trophy_monaco' or donor_name not in stock:
            raise SystemExit(f'{tid}: donor {donor_name} is not a podium trophy this tool copies')
        if grip != 'none' and (grip not in stock or grip.startswith('trophy_f2')):
            raise SystemExit(f'{tid}: grip {grip} is not a stock podium trophy (or "none")')
        if tid in ids:
            raise SystemExit(f'{tid} is in the list twice')
        ids.add(tid)
        donor = trophy.Model(podium, trophy.podium_idf(donor_name))
        d = os.path.join(out, tid)
        os.makedirs(d)
        ops, src = [], t['source']
        variants, second = {}, None
        if '.erp:' in src:
            path, part = src.split('.erp:', 1)
            src_arc = trophy.Archive(trophy.stock_check(path + '.erp'))
            g = trophy.model_geometry(trophy.Model(src_arc, src_arc.find_model(part)))
            copy_from = [(path + '.erp', src_arc)]
        else:
            def obj_part(path, overrides, tag):
                """An OBJ's Geometry with its materials made; plus, a slot each, its 2nd/3rd place colour variants
                ({place: material}) from colour maps named <colour>_2nd / <colour>_3rd next to it."""
                obj = os.path.join(base, path)
                g = trophy.obj_geometry(trophy.read_obj(obj))
                specs = materials.mtl_textures(obj)
                specs.update(overrides)
                used = {sl for _, parts in g.objects for sl, _ in parts}
                g.materials, variants = {}, {}
                for slot, spec in specs.items():
                    if slot not in used:
                        continue
                    if isinstance(spec, str):
                        g.materials[slot] = spec  # a game material
                        continue
                    g.materials[slot], made = add_material(spec, f'{tag}_{slot}')
                    for place in PLACES:
                        vspec, changed = dict(spec), set()
                        for key in MAP_KEYS:  # <map>_2nd.png beside any of the material's maps replaces it there
                            if not isinstance(spec.get(key), str) or spec[key] in materials.texture.SURFACE_PRESETS:
                                continue
                            stem, ext = os.path.splitext(spec[key])
                            # a map that is itself a place's (a 2nd/3rd-only model's X_Albedo_2nd.png) names its
                            # siblings from the stem without the suffix
                            stem = re.sub(r'_(2nd|3rd)$', '', stem)
                            var = stem + '_' + place + ext
                            if var != spec[key] and os.path.isfile(os.path.join(base, var)):
                                vspec[key] = var
                                changed.add(key)
                        if changed:  # maps without a variant are the winner's textures, shared
                            kinds = {'colour' if k == 'colour' else 'normal' if k == 'normal' else 'surface'
                                     for k in changed}
                            variants.setdefault(slot, {})[place] = add_material(
                                vspec, f'{tag}_{slot}_{place}', {k: v for k, v in made.items() if k not in kinds})[0]
                return g, variants

            def add_material(spec, tag, reuse=None):
                if 'reflections' in t and 'reflections' not in spec:  # the trophy's setting, for each material
                    spec = dict(spec, reflections=t['reflections'])
                mat, mops, made = materials.custom_material(podium, spec, tag, os.path.join(d, 'tex'), base, reuse)
                for o in mops:  # custom_material names its files from the repo root
                    o['sources'] = [rel(os.path.join(materials.ROOT, s)) for s in o['sources']]
                    o.pop('erp', None)
                ops.extend(mops)
                return mat, made

            g, variants = obj_part(src, t.get('materials', {}), tid)
            second = None
            if t.get('second_source'):  # the 2nd and 3rd place trophy, a model of its own
                second = obj_part(t['second_source'], t.get('second_materials', {}), tid + '_p')
            copy_from = [(p, trophy.Archive(trophy.stock_check(p))) for p in t.get('copy_from', [])]
        if t.get('rotate'):  # degrees about the vertical axis, seen from above, anticlockwise
            for x in [g] + ([second[0]] if second else []):
                rotate(x, float(t['rotate']))
        h = t.get('height', 'grip')
        tall = g.pos[:, 1].max() - min(0.0, g.pos[:, 1].min())  # the winner's trophy sets the scale of both
        constructor = t.get('constructor', '1st')
        if constructor not in ('1st', 'podium') + PLACES:
            raise SystemExit(f'{tid}: "constructor" is 1st, 2nd, 3rd or podium, not {constructor!r}')
        if constructor == 'podium' and not second:
            raise SystemExit(f'{tid}: "constructor": "podium" needs a "second_source"')
        if h in ('grip', 'donor'):  # the height of the trophy the winner's hand pose was made for
            ref = donor if grip in ('none', donor_name) else trophy.Model(podium, trophy.podium_idf(grip))
            h = float(ref.attr[(1, 0)][:, 1].max())
        scale = float(h) / tall if h else 1.0
        if t.get('second_height'):  # the second model's own height in metres, instead of the winner's scale
            if not second:
                raise SystemExit(f'{tid}: "second_height" needs a "second_source"')
            g2 = second[0]
            tall2 = g2.pos[:, 1].max() - min(0.0, g2.pos[:, 1].min())
            g2.pos = g2.pos * (float(t['second_height']) / scale / tall2)  # build_slot then scales it by scale
        if t.get('offset_winner_only'):  # the other three keep the model where it was: a second copy of its vertices
            if second and constructor != 'podium' or not second and constructor != '1st':
                raise SystemExit(f'{tid}: "offset_winner_only" needs "constructor": "podium" with a "second_source", and '
                                 f'no "constructor" without one')
            if not second:  # with a second model the other three have their own vertices already
                second, constructor = (copy.copy(g), variants), 'podium'
        if t.get('offset'):  # metres in game, [right, towards the viewer]: which part of it sits in the hand
            for x in [g] + ([second[0]] if second and not t.get('offset_winner_only') else []):
                x.pos = x.pos + np.array([t['offset'][0], 0, t['offset'][1]]) / scale
        if variants or second or constructor != '1st':
            g = by_place(g, variants, second, constructor)
        built, notes, mats = trophy.build_slot(donor, g, None, scale)
        model_ops = []
        for res, rtype, frs in newtype.renamed_model(podium, donor_name, built, tid):
            tag = re.sub(r'[^a-z0-9]+', '_', res.rsplit('/', 1)[1].lower()).strip('_')
            paths = []
            for i, b in enumerate(frs):
                paths.append(os.path.join(d, f'{tag}.{i}.bin'))
                open(paths[-1], 'wb').write(b)
            model_ops.append({'op': 'add-resource', 'resource': res, 'type': rtype, 'sources': [rel(p) for p in paths]})
        copies = []
        added = {o['resource'] for o in ops}
        for m in mats:
            if m in podium.res or m in added:
                continue
            hit = next(((p, a) for p, a in copy_from if m in a.res), None)
            if not hit:
                raise SystemExit(f'{tid}: {m} is not in the podium archive or in {[p for p, _ in copy_from]}')
            p, a = hit
            for r in [m] + trophy.material_deps(a, m):
                if r not in podium.res and not any(c['resource'] == r for c in copies):
                    copies.append({'op': 'copy-resource', 'from_erp': p, 'resource': r})
        entry = {'id': tid, 'name': t.get('name', tid), 'donor': donor_name, 'grip': grip, 'tracks': t.get('tracks', []),
                 'ops': copies + ops + model_ops}
        if t.get('preview'):
            pv = os.path.join(d, 'preview' + os.path.splitext(t['preview'])[1].lower())
            shutil.copyfile(os.path.join(base, t['preview']), pv)
            entry['preview'] = rel(pv)
        # the packed surface maps are only a step on the way to the game textures: keep them out of the addon
        keep = {s for o in entry['ops'] for s in o.get('sources', [])} | {entry.get('preview')}
        for folder, _, files in os.walk(d):
            for f in files:
                if rel(os.path.join(folder, f)) not in keep:
                    os.remove(os.path.join(folder, f))
        pack.append(entry)
        print(f'{tid}: from {donor_name} <- {src}, scaled {scale:.3f} to {h:.3f} m; {len(entry["ops"])} resources')
        for n in notes:
            print('  ' + n)
    json.dump({'schema_version': PACK_SCHEMA, 'trophies': pack}, open(os.path.join(out, 'pack.json'), 'w',
              newline='\n'), indent=2)
    os.remove(os.path.join(out, MARKER))
    print(f'{out}: {len(pack)} trophies')


if __name__ == '__main__':
    main()
