"""The fixed pictures the build draws with PIL that never depend on a layout, made once here for the helper to carry
(helper/assets): the start lights' disc (128 x 128, PIL's ellipse, resized), and Spool Up's two words (1672 x 944,
Bahnschrift Bold 170 px, centred across, at y 190: 2.1.8, above the start lights), exactly as tools/build_ui.py draws them."""
import os
from PIL import Image, ImageDraw, ImageFont

OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'assets')
os.makedirs(OUT, exist_ok=True)
size = 128
disc = Image.new('L', (size * 4, size * 4), 0)
ImageDraw.Draw(disc).ellipse([8, 8, size * 4 - 9, size * 4 - 9], fill=255)
disc.resize((size, size), Image.LANCZOS).save(os.path.join(OUT, 'circle.png'), optimize=True)
f = ImageFont.truetype(os.path.join(os.environ.get('WINDIR', 'C:/Windows'), 'Fonts', 'bahnschrift.ttf'), 170)
f.set_variation_by_name('Bold')
for tag, word in (('c', 'CHARGE TURBO'), ('f', 'TURBO FULL')):
    img = Image.new('L', (1672, 944), 0)
    ImageDraw.Draw(img).text((835, 190), word, font=f, fill=255, anchor='mm')
    img.save(os.path.join(OUT, f'spool_{tag}.png'), optimize=True)
print('assets:', sorted(os.listdir(OUT)))
