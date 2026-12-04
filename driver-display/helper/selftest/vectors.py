"""Test vectors for the Rust port: BC7 (random, gradients, real page and label pictures through texture.bc7_white),
an archive listing with fragment hashes (erp.py), and a material / binding / view made by texture.py."""
import os
import random
import struct
import sys

TOOLS = r'C:\Users\jay-s\Documents\GitHub\swofty-addons\driver-display\tools'
sys.path.insert(0, TOOLS)
import texture  # noqa: E402
import erp  # noqa: E402
from PIL import Image  # noqa: E402

OUT = os.path.dirname(os.path.abspath(__file__))
GAME_ERP = r'E:\Steam\steamapps\common\F1 25\2025_asset_groups\ui_package\flow_race_assets_f1.erp'


def fnv64(b):
    h = 0xcbf29ce484222325
    for c in b:
        h = ((h ^ c) * 0x100000001b3) & 0xffffffffffffffff
    return h


# ---- BC7
rnd = random.Random(7)
imgs = []
for w, h in ((4, 4), (8, 8), (16, 12), (64, 32)):
    imgs.append((w, h, bytes(rnd.randrange(256) for _ in range(w * h))))
    imgs.append((w, h, bytes((x * 255 // max(1, w - 1)) for y in range(h) for x in range(w))))
    imgs.append((w, h, bytes(rnd.choice((0, 0, 0, 255, 128)) for _ in range(w * h))))
for p in ('ferrari/r_pic.png', 'ferrari/d_pic.png', 'tribute/r_pic.png', 'elementtest/s_pic.png'):
    im = Image.open(os.path.join(TOOLS, '..', 'screens', p)).convert('L').resize((836, 472))
    w, h = 836 // 4 * 4, 472 // 4 * 4
    imgs.append((w, h, im.crop((0, 0, w, h)).tobytes()))
with open(os.path.join(OUT, 'bc7.bin'), 'wb') as f:
    for w, h, a in imgs:
        f.write(struct.pack('<II', w, h) + a + texture.bc7_white(a, w, h))
print('bc7 vectors', len(imgs))

# ---- an archive listing
fb = open(GAME_ERP, 'rb').read()
stock_material = None
with open(os.path.join(OUT, 'erp_py.txt'), 'w', encoding='latin1', newline='\n') as f:
    for name, rtype, frags in erp.entries(fb):
        hs = ' '.join(f'{fr[0]}:{fnv64(erp.fragment(fb, fr)):016x}' for fr in frags)
        f.write(f'{name}\t{rtype}\t{hs}\n')
        if name.endswith('lcd_default.material') and stock_material is None:
            stock_material = erp.fragment(fb, frags[0])
print('erp listing written')

# ---- material, binding, view
open(os.path.join(OUT, 'stock.material'), 'wb').write(stock_material)
view = 'eaid://ui_package/art/textures/rd_ovl_abc1.tif'
open(os.path.join(OUT, 'mat_py.bin'), 'wb').write(texture.material(stock_material, view, (12, 200, 99, 180), uber=True))
pairs = [('mesh_a', 'eaid://x/m1.material'), ('mesh_b', 'eaid://x/m2.material'), ('mesh_a', 'eaid://x/m2.material')]
open(os.path.join(OUT, 'bind_py.bin'), 'wb').write(texture.binding(pairs))
open(os.path.join(OUT, 'view_py.bin'), 'wb').write(texture.view(view + '.image', 3) + texture.surface_head(640, 360))
print('material / binding / view written')
