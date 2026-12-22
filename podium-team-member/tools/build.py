# Builds the addon's files from the game's own (game closed): python tools/build.py
#
# The person who collects the constructors' trophy is the winning team's lead engineer: scene engineer_<team> in
# <year>-lead_engineer.scene, which every team's archive in careerhub/lead_engineer carries. The teams' scenes are the
# same apart from the names and the face; the game puts the team's kit on whichever scene it spawns. This adds one
# scene a face, podium_rep_<face>, to each of those files, for the 39 generic men's heads the game keeps loaded for its
# podium officials (malegenericheads). No stock scene is changed. The dll picks the scene. It also writes
# native/src/faces.hpp, the dll's list of them.
import glob
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(HERE, '..', 'immersive-trophies', 'tools'))
import bxml  # noqa: E402
import erp  # noqa: E402
import trophy  # noqa: E402

SCENES = '2025_asset_groups/animation_package/scenes/'
DIR = SCENES + 'careerhub/lead_engineer/'
POOL = 'eaid://animation_package/scenes/global/malegenericheads.scene'
NOT_USED = {'male_225'}  # the official who hands the trophy over (macro mesh_official_trophy)
PREFIX = 'podium_rep_'


def pool():
    data = open(trophy.stock_check(SCENES + 'global/global.erp'), 'rb').read()
    frags = next(fr for n, _, fr in erp.entries(data) if n == POOL)
    root, _ = bxml.parse(erp.fragment(data, frags[0]))
    meshes = [bxml.attr(e, b'name') for e in bxml.elements(root) if e[0] == b'global_macro']
    heads = open(trophy.stock_check(SCENES + 'global/malegenericheads.erp'), 'rb').read()
    names = {n for n, _, _ in erp.entries(heads)}
    out = {}
    for m in meshes:
        face = re.search(r'/(male_\w+)/idf/', m.decode())[1]
        hair = m.decode().replace('_rig_head_morph_v2', '_hair').replace('idf/', 'idf/kitpart_hair/')
        if face in NOT_USED:
            continue
        for need in (m.decode(), hair):
            if f'{need}.idf?model' not in names:
                raise SystemExit(f'{face}: {need} is not in malegenericheads.erp')
        out[face] = m
    return out


def add_faces(frag0, faces):
    root, tail = bxml.parse(frag0)
    scenes = [s for s in root[2] if s[0] == b'scene']
    # a template with the common parts: body, racecrewclothes, Head, Hair
    src = next(s for s in scenes if any((bxml.attr(e, b'id') or b'').endswith(b':Hair') for e in bxml.elements(s)))
    old = next(bxml.attr(e, b'id') for e in bxml.elements(src) if e[0] == b'actor')
    at = max(i for i, s in enumerate(root[2]) if s[0] == b'scene') + 1
    new = []
    for face, mesh in faces.items():
        s = bxml.clone(src)
        bxml.set_attr(s, b'name', (PREFIX + face).encode())
        heads = 0
        for e in bxml.elements(s):
            i = bxml.attr(e, b'id')
            if i == old or (i or b'').startswith(old + b':'):
                bxml.set_attr(e, b'id', b'podium_rep' + i[len(old):])
            if e[0] == b'part' and i == old + b':Head':
                bxml.set_attr(e, b'mesh', mesh)
                heads += 1
        if heads != 1:
            raise SystemExit(f'{bxml.attr(src, b"name")}: {heads} heads, not 1')
        new.append(s)
    root[2][at:at] = new
    return root, tail


def main():
    faces = pool()
    out = os.path.join(HERE, 'erp')
    os.makedirs(out, exist_ok=True)
    for f in glob.glob(os.path.join(out, '*')):
        os.remove(f)
    ops, done = [], {}
    for path in sorted(glob.glob(os.path.join(trophy.GAME, DIR, '*.erp'))):
        rel = DIR + os.path.basename(path)
        data = open(trophy.stock_check(rel), 'rb').read()
        found = [(n, fr) for n, t, fr in erp.entries(data) if t == 'ActorSceneData']
        if len(found) != 1:
            raise SystemExit(f'{rel}: {len(found)} scene files, not 1')
        name, fr = found[0]
        stock = [erp.fragment(data, x) for x in fr]
        if len(stock) != 2:
            raise SystemExit(f'{rel}: {len(stock)} fragments, not 2')
        file = name.rsplit('/', 1)[1]
        if file not in done:
            root, tail = add_faces(stock[0], faces)
            for i, b in enumerate((bxml.write(root, tail), bxml.tsmd(root, *stock))):
                open(os.path.join(out, f'{file}.{i}'), 'wb').write(b)
            done[file] = stock
        elif done[file] != stock:
            raise SystemExit(f'{rel}: its {file} differs from the other archives\' copy')
        for i in range(2):
            ops.append({'op': 'replace-resource', 'erp': rel, 'resource': name, 'fragment': i,
                        'source': f'erp/{file}.{i}'})
    json.dump({'schema_version': 1, 'ops': ops}, open(os.path.join(out, 'ops.json'), 'w', newline='\n'), indent=1)
    with open(os.path.join(HERE, 'native', 'src', 'faces.hpp'), 'w', newline='\n') as h:
        h.write('// Written by tools/build.py: the scenes it adds, one a face.\n#pragma once\n\n'
                'inline constexpr const char *kFaces[] = {\n')
        h.writelines(f'    "{PREFIX}{f}",\n' for f in faces)
        h.write('};\n')
    print(f'{len(faces)} faces in {len(done)} scene files, {len(ops) // 2} archives')


main()
