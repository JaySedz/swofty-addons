"""A layout using what the real ones don't: rounded grey boxes, grey pictures resized, a coloured picture, vertical
and horizontal bars, solid bars, rounded cells, odd sizes (halves), long labels, every value and cell, per-page
elements. Written to selftest/stress-layout.json for convert_cmp.py."""
import base64
import io
import json
import os
import random
from PIL import Image, ImageDraw

r = random.Random(3)
ALL = list('rqsdept')


def png_url(im):
    b = io.BytesIO()
    im.save(b, 'PNG')
    return 'data:image/png;base64,' + base64.b64encode(b.getvalue()).decode()


grey = Image.new('L', (300, 170), 0)
ImageDraw.Draw(grey).ellipse((20, 20, 280, 150), outline=200, width=6)
ImageDraw.Draw(grey).line((0, 85, 300, 85), fill=255, width=3)
grey_rgb = Image.merge('RGB', [grey] * 3)
colour = Image.new('RGB', (64, 64), (200, 30, 30))
E = []


def add(element, x, y, w, h, **kw):
    E.append(dict(element=element, x=x, y=y, w=w, h=h, pages=kw.pop('pages', ALL[:]), **kw))


for i in range(12):
    add('box', r.randrange(0, 1200), r.randrange(0, 650), r.randrange(20, 300), r.randrange(10, 200),
        colour=r.choice(['#ffffff', '#808080', '#d8d8d8', '#202020', '#000000', '#ff2020', '#20c020']),
        radius=r.choice([0, 0, 5, 12, 30]), pages=r.sample(ALL, r.randrange(1, 8)))
add('hline', 0, 300, 1280, 3, colour='#d8d8d8')
add('picture', 100, 100, 300, 170, src=png_url(grey))                 # same size
add('picture', 500, 100, 411, 233, src=png_url(grey_rgb))             # an RGB grey one, resized up
add('picture', 900, 400, 150, 85, src=png_url(grey), pages=['d', 'e'])  # resized down
add('picture', 10, 600, 64, 64, src=png_url(colour))                  # coloured: left out
keys = ['speed', 'speed_unit', 'gear', 'sgear', 'rpm', 'cur', 'last', 'pb', 'delta', 'pos', 'lap', 'togo', 'tl', 'st',
        'bb', 'diff', 'fu', 'ca', 'cb', 'word', 'rj', 'pwl', 'tyn', 'tyre_age', 'code_a', 'code_b', 'pst', 'wing', 'scd',
        'soc', 'mix', 'ersmode']
for k in keys:
    add(k, r.randrange(0, 1100), r.randrange(0, 650), r.randrange(30, 300) + 0.5 * r.randrange(2), r.randrange(15, 90),
        align=r.choice(['left', 'centre', 'right', '']), colour=r.choice(['#ffffff', '#0a0a0c', '#22ee66', '#c070ff']),
        otBlue=r.random() < 0.5)
for k, extra in (('tyres', {'corner': 'fl'}), ('tyres', {'corner': 'rr', 'radius': 14}), ('wears', {'corner': 'wfr'}),
                 ('wears', {'corner': 'wrl', 'radius': 9}), ('sectors', {'corner': 's2'}), ('lastsec', {}),
                 ('deltabox', {'radius': 6}), ('scstatus', {}), ('straight', {'colour': '#ff8800'}),
                 ('overtake', {'radius': 8, 'onColour': '#00ffaa'}), ('car', {}), ('alert', {})):
    add(k, r.randrange(0, 1000), r.randrange(0, 600), r.randrange(60, 280), r.randrange(40, 150) + 0.5, **extra)
add('battery', 20, 650, 601, 61, segments=17, colour='#00e5ff', track='#112233', otMode='none')
add('battery', 1200, 100, 60, 401, vertical=True, solid=True, otColour='#ff00ff', pages=['q'])
add('fuelbar', 700, 650, 301, 45, vertical=False, segments=9)
add('fuelbar', 1100, 300, 50, 333, solid=True)
add('ers', 640, 400, 333, 60)
add('ers', 30, 320, 61, 251)
add('deploy', 1000, 20, 260, 30.5, colour='#ff8800', track='#331100', pages=['r', 'q', 's'])  # 2.2.10: a sideways one, some pages
add('label', 400, 500, 120, 26, text='A VERY LONG LABEL THAT DOES NOT FIT', colour='#c8c8d0')
add('label', 400, 540, 200, 30.5, text='Mixed Case')
add('mystery', 1, 1, 10, 10)
json.dump({'format': 'dd-layout-1', 'canvas': [1280, 720], 'elements': E},
          open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'stress-layout.json'), 'w'), indent=1)
print(len(E), 'elements')
