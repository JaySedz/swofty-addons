# Materials of a trophy pack: textures from an OBJ's MTL file or from trophies.json, made into game textures and a
# material copied from a podium trophy material (see the README's "Your own textures").
import os
import re

import texture
import trophy

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BASE_MATERIAL = 'eaid://environment_package/core_assets/objects/materials/trophy/trophy_closed_a_01_01.material'
GLOW_BASE = 'eaid://environment_package/core_assets/objects/materials/podium/core_podium_flag_1st_a_02.material'
MATERIAL_DIR ='eaid://environment_package/core_assets/objects/materials/trophy/'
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


def custom_material(podium, spec, tag, raw_dir, folder, reuse=None):
    """A new material from spec (colour/normal/surface maps, see trophies.json) on a copy of a podium trophy material.
    reuse: {kind: texture view path} of maps another material of the same base already added (a 2nd/3rd place colour
    variant shares the 1st's normal and surface maps). Returns (material path, [ops], {kind: texture view path})."""
    # the trophy material's shader (object_opaque_velocity) leaves its glow out (1.0.1-1.0.2: levels 100 and 3000 looked
    # the same), so a glowing material copies the podium's lit flag screen (object_opaque, glow 1000 in game) instead
    base_name = spec.get('base', GLOW_BASE if 'glow' in spec else BASE_MATERIAL)
    base = podium.frags(base_name)[0]
    views = trophy.material_deps(podium, base_name)
    ops, swaps, made = [], {}, {}
    reuse = reuse or {}
    os.makedirs(raw_dir, exist_ok=True)
    spec = dict(spec)
    if 'surface' in reuse:
        pass
    elif any(k in spec for k in PBR) and 'surface' not in spec:
        spec['surface'] = pack_surface(spec, folder, os.path.join(raw_dir, re.sub(r'[^a-z0-9]+', '_', tag.lower()) + '_s.png'))
    elif any(k in spec for k in PBR):
        raise SystemExit(f'{tag}: give "surface" or "metallic"/"roughness"/"ao", not both')
    for kind, end in MAPS:
        old = next((v for v in views if v.endswith(end)), None)
        if old is None:
            raise SystemExit(f'{base_name} has no {end} texture')
        if kind in reuse:
            swaps[old] = made[kind] = reuse[kind]
            continue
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
        swaps[old] = made[kind] = new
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
    out = texture.retexture(base, swaps)
    if 'glow' in spec:
        out = glow(out, spec['glow'], tag)
    if spec.get('reflections'):
        out = reflections(out, spec['reflections'], tag)
    open(p, 'wb').write(out)
    ops.append({'op': 'add-resource', 'erp': trophy.PODIUM, 'resource': mat, 'type': 'GfxMaterialRes',
                'sources': [rel(p)]})
    return mat, ops, made


def material_floats(raw):
    """{parameter name: (value offset, float count)} of a GfxMaterialRes: a count, then from 0x20 one 36-byte entry
    per parameter (name offset, ?, type, ?, byte size, ?, constant-buffer offset, value offset, ?), then the values;
    the names follow the shader path. Type 2 entries are textures and are left out."""
    import struct
    n, = struct.unpack_from('<I', raw, 0)
    m = re.search(rb'eaid://shader_package/[ -~]+?\.nefx2\0', raw)
    if not m:
        raise SystemExit('material has no shader path')
    names, values = m.end(), 0x20 + n * 36
    out = {}
    for i in range(n):
        e = struct.unpack_from('<9I', raw, 0x20 + i * 36)
        name = raw[names + e[0]:raw.index(b'\0', names + e[0])].decode('ascii')
        if e[2] != 2:
            out[name] = (values + e[7], e[4] // 4)
    return out


def glow(raw, spec, tag):
    """The material's own glow switched on: "glow" is a level, or {"level", "colour": [r, g, b] 0-1,
    "self_illumination"}. The glow takes the colour map's colours (the game's screens and LED pit-lane clock glow with a
    white glow colour), so the material's dark parts barely glow. Stock values: pit-lane clock 100 (self-illumination
    100), pit perches 40-75, garage screens 3000."""
    import struct
    if isinstance(spec, (int, float)):
        spec = {'level': spec}
    params = material_floats(raw)
    out = bytearray(raw)
    for key, name, count in (('level', 'me_glowLevel', 1), ('colour', 'me_glowColour', 3),
                             ('self_illumination', 'me_selfIlluminationLevel', 1)):
        if key not in spec:
            continue
        v = spec[key] if isinstance(spec[key], list) else [spec[key]]
        if name not in params or params[name][1] != count or len(v) != count:
            raise SystemExit(f'{tag}: "glow" {key}: {name} takes {count} number(s)')
        struct.pack_into(f'<{count}f', out, params[name][0], *map(float, v))
    print(f'  {tag} glow: {spec}')
    return bytes(out)


# every trophy material in the podium scene, stock ones too, has cubemap and screen-space reflections off and the stock
# specular anti-aliasing (gsaa: dense or bumpy surfaces made rougher against sparkle), so polished metal looks matte
REFLECTIONS = {'cubemaps': ('me_useCubemaps', 1.0), 'ssrt': ('me_useSSRT', 1.0),
               'gsaa_variance': ('me_gsaaScreenSpaceVariance', 0.05), 'gsaa_threshold': ('me_gsaaThreshold', 0.1)}


def reflections(raw, spec, tag):
    """Experimental: "reflections": true switches on the material's cubemap and screen-space reflections and lowers
    its specular anti-aliasing (stock variance 0.159, threshold 0.565). An object sets each value itself, e.g.
    {"ssrt": 0, "gsaa_threshold": 0.3}; "roughness": 0.5 scales a packed roughness map (metallic/roughness
    PNGs, not a ready surface map)."""
    import struct
    values = {k: v for k, (_, v) in REFLECTIONS.items()}
    if isinstance(spec, dict):
        spec = {k: v for k, v in spec.items() if k != 'roughness'}  # applied when the surface map is packed
        bad = set(spec) - set(values)
        if bad:
            raise SystemExit(f'{tag}: "reflections" takes {", ".join(values)}, not {", ".join(sorted(bad))}')
        values.update(spec)
    params = material_floats(raw)
    out = bytearray(raw)
    for key, v in values.items():
        name = REFLECTIONS[key][0]
        if name not in params:
            raise SystemExit(f'{tag}: "reflections": the material has no {name}')
        struct.pack_into('<f', out, params[name][0], float(v))
    print(f'  {tag} reflections: {values}')
    return bytes(out)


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

    rough = plane(maps['roughness'])
    refl = spec.get('reflections')
    if isinstance(refl, dict) and 'roughness' in refl:  # sharper reflections without re-exporting the maps
        rough = rough * float(refl['roughness'])
        print(f'  roughness x {refl["roughness"]}: mean {rough.mean():.3f}')
    rgb = np.dstack([plane(maps['ao']), 1 - rough, plane(maps['metallic'])])
    Image.fromarray(np.clip(rgb * 255 + 0.5, 0, 255).astype(np.uint8)).save(out)
    print(f'  surface map packed from {", ".join(k for k in PBR if k in spec) or "defaults"}: {size[0]} x {size[1]}')
    return os.path.abspath(out)


def rel(p):
    return os.path.relpath(p, ROOT).replace('\\', '/')
