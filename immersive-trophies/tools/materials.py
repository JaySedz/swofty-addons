# Materials of a trophy pack: textures from an OBJ's MTL file or from trophies.json, made into game textures and a
# material copied from a podium trophy material (see the README's "Your own textures").
import os
import re

import texture
import trophy

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BASE_MATERIAL = 'eaid://environment_package/core_assets/objects/materials/trophy/trophy_closed_a_01_01.material'
MATERIAL_DIR = 'eaid://environment_package/core_assets/objects/materials/trophy/'
MAPS = (('colour', '_d.tif'), ('normal', '_n.tif'), ('surface', '_s.tif'))


def mtl_textures(obj_path):
    """{material name: {'colour', 'normal', 'surface': png}} from the OBJ's MTL files: map_Kd; norm, map_Bump or
    bump; and an export's '# surface map:' line. A material whose maps are all an export's own (*.game.png) is left
    out, so it keeps its game material; one with a map of its own uses all of its maps."""
    out, cur = {}, None
    folder = os.path.dirname(obj_path)
    keys = {'map_Kd': 'colour', 'norm': 'normal', 'map_Bump': 'normal', 'bump': 'normal', 'map_bump': 'normal',
            'map_Pm': 'metallic', 'map_Pr': 'roughness'}  # Blender writes map_Pm / map_Pr for linked images
    for line in open(obj_path, encoding='utf-8', errors='replace'):
        if not line.startswith('mtllib '):
            continue
        mtl = os.path.join(folder, line[7:].strip())
        if not os.path.isfile(mtl):
            continue
        for ml in open(mtl, encoding='utf-8', errors='replace'):
            if ml.startswith('# surface map:'):
                t = ['surface', ml.split(':', 1)[1].strip()]
            else:
                t = ml.split()
            if not t:
                continue
            if t[0] == 'newmtl':
                cur = out.setdefault(' '.join(t[1:]), {})
            elif cur is not None and (t[0] in keys or t[0] == 'surface') and len(t) > 1:
                path = os.path.normpath(os.path.join(os.path.dirname(mtl), t[-1]))
                if os.path.isfile(path):
                    cur[keys.get(t[0], 'surface')] = path
    return {k: v for k, v in out.items()
            if 'colour' in v and not all(p.endswith('.game.png') for p in v.values())}


def custom_material(podium, spec, tag, raw_dir, folder):
    """A new material from spec (colour/normal/surface maps, see trophies.json) on a copy of a podium trophy material.
    Returns (material path, [ops])."""
    base_name = spec.get('base', BASE_MATERIAL)
    base = podium.frags(base_name)[0]
    views = trophy.material_deps(podium, base_name)
    ops, swaps = [], {}
    os.makedirs(raw_dir, exist_ok=True)
    spec = dict(spec)
    if any(k in spec for k in PBR) and 'surface' not in spec:
        spec['surface'] = pack_surface(spec, folder, os.path.join(raw_dir, re.sub(r'[^a-z0-9]+', '_', tag.lower()) + '_s.png'))
    elif any(k in spec for k in PBR):
        raise SystemExit(f'{tag}: give "surface" or "metallic"/"roughness"/"ao", not both')
    for kind, end in MAPS:
        old = next((v for v in views if v.endswith(end)), None)
        if old is None:
            raise SystemExit(f'{base_name} has no {end} texture')
        src = spec.get(kind)
        if kind == 'colour' and not src:
            raise SystemExit(f'{tag}: a custom material needs "colour" (a PNG)')
        if kind == 'surface' and src is None:
            src = 'metal'
        if isinstance(src, str) and src not in texture.SURFACE_PRESETS:
            src = os.path.join(folder, src)
            if not os.path.isfile(src):
                raise SystemExit(f'{tag}: {src} is missing')
        fmt, w, h, mips, data = texture.encode(kind, src, spec.get('normal_style', 'opengl') == 'opengl')
        new = texture.texture_name(old, tag)
        swaps[old] = new
        stem = os.path.join(raw_dir, new.rsplit('/', 1)[1])
        open(stem + '.head', 'wb').write(texture.surface_head(fmt, w, h, mips))
        open(stem + '.pixels', 'wb').write(data)
        open(stem + '.view', 'wb').write(texture.view(fmt, mips, new + '.image'))
        ops.append({'op': 'add-resource', 'erp': trophy.PODIUM, 'resource': new + '.image', 'type': 'GfxSurfaceRes',
                    'sources': [rel(stem + '.head'), rel(stem + '.pixels')]})
        ops.append({'op': 'add-resource', 'erp': trophy.PODIUM, 'resource': new, 'type': 'GfxSRVResource',
                    'sources': [rel(stem + '.view')]})
        print(f'  {tag} {kind}: {w} x {h}, {mips} mips -> {new.rsplit("/", 1)[1]}')
    slug = re.sub(r'[^a-z0-9]+', '_', tag.lower()).strip('_')
    mat = MATERIAL_DIR + 'pt_' + slug + '.material'
    p = os.path.join(raw_dir, 'pt_' + slug + '.material')
    open(p, 'wb').write(texture.retexture(base, swaps))
    ops.append({'op': 'add-resource', 'erp': trophy.PODIUM, 'resource': mat, 'type': 'GfxMaterialRes',
                'sources': [rel(p)]})
    return mat, ops


PBR = ('metallic', 'roughness', 'ao')
# what a map left out stands for: fully metallic, the cabinet trophy's polished gold (gloss 211), no occlusion
PBR_DEFAULT = {'metallic': 1.0, 'roughness': 1 - 211 / 255, 'ao': 1.0}


def pack_surface(spec, folder, out):
    """The game's surface map from separate maps, as Substance and Blender export them: red = ambient occlusion,
    green = gloss (255 - roughness), blue = metallic. Each of "metallic", "roughness" and "ao" is a greyscale PNG
    (white = 1) or a number from 0 to 1. Returns the packed PNG's path (absolute, so the caller's join keeps it)."""
    import numpy as np
    from PIL import Image
    maps, size = {}, None
    for k in PBR:
        v = spec.get(k, PBR_DEFAULT[k])
        if isinstance(v, str):
            p = os.path.join(folder, v)
            if not os.path.isfile(p):
                raise SystemExit(f'{p} is missing')
            im = Image.open(p)
            maps[k] = im.convert('I;16') if im.mode.startswith('I') else im.convert('L')
            size = max(size or (0, 0), im.size)
        elif isinstance(v, (int, float)) and 0 <= v <= 1:
            maps[k] = float(v)
        else:
            raise SystemExit(f'"{k}": a PNG or a number from 0 to 1, not {v!r}')
    size = size or (4, 4)

    def plane(v):
        if isinstance(v, float):
            return np.full((size[1], size[0]), v)
        a = np.asarray(v.resize(size, Image.LANCZOS), np.float64)
        return a / (65535.0 if v.mode.startswith('I') else 255.0)

    rgb = np.dstack([plane(maps['ao']), 1 - plane(maps['roughness']), plane(maps['metallic'])])
    Image.fromarray(np.clip(rgb * 255 + 0.5, 0, 255).astype(np.uint8)).save(out)
    print(f'  surface map packed from {", ".join(k for k in PBR if k in spec) or "defaults"}: {size[0]} x {size[1]}')
    return os.path.abspath(out)


def rel(p):
    return os.path.relpath(p, ROOT).replace('\\', '/')
