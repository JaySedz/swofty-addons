"""The screen file editing, Python against Rust: the same edits (selftest/edit_ops.json) made on the game's stock
lcd_display.idf and race_assets_f1.ui by tools/build_ui.py's classes and by `driver-display-helper selftest edit`,
then strip_stock, order_widgets, order_nodes and archive_check on both; the written files compared byte for byte.

usage: python selftest/edit_cmp.py ["<F1 25 folder>"]"""
import json
import os
import subprocess
import sys

HELPER = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(HELPER)
GAME = sys.argv[1] if len(sys.argv) > 1 else r'E:\Steam\steamapps\common\F1 25'
sys.argv = [sys.argv[0], GAME]
os.environ.setdefault('DD_SCREEN', 'ferrari')
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import build_ui as B  # noqa: E402

OUT = os.path.join(HELPER, 'target', 'edit_cmp')
os.makedirs(OUT, exist_ok=True)
EXE = os.path.join(HELPER, 'target', 'release', 'driver-display-helper.exe')

# the edits: texts, rectangles, labels, groups, moves, a bound text; the colours put widgets in every ordering class
ops = []
for i in range(40):
    ops.append(['text', f'rd_t{i:02d}', 'speedo_value', 0.1 * i - 2.0, 0.05 * i - 1.0, ['OSD_24_bold', 'OSD_80_bold', None][i % 3],
                [None, 2.5, 4.6][i % 3], [None, 30, 72][i % 3], i % 5 == 0, ['left', None][i % 2]])
for i in range(25):
    ops.append(['rect', f'rd_b{i:02d}', 0.13 * i - 2.5, 0.07 * i - 1.2, 0.3 + 0.01 * i, 0.2 + 0.02 * i, 10 + i % 7, None, i % 4 == 0])
names = ['rd_row_a', 'rd_pop_b', 'rd_full_c', 'rd_x', 'rd_y_f', 'rd_z']
for i in range(40):
    nm = names[i % len(names)] + f'{i:02d}' + ('_f_w' if i % 7 == 0 else '_w')
    col = [[240, 240, 240], [255, 0, 0], None, [10, 10, 12], [40, 225, 60]][i % 5]
    ops.append(['label', nm, f'rd_t{i:02d}', f'#ui_menu_data.hud_x{i}', 'speedo_speed', '-', col,
                None if i % 3 else f'#ui_menu_data.hud_v{i}', i % 4 == 0])
for i in range(25):
    col = [None, [250, 230, 40], [235, 235, 235], [12, 34, 56]][i % 4]
    ops.append(['group', f'rd_g{i:02d}_w', [f'rd_b{i:02d}'] + ([f'rd_b{(i + 1) % 25:02d}'] if i % 3 == 0 else []),
                None if i % 2 else f'#ui_menu_data.hud_g{i}', i % 5 == 1, col,
                'eaid://ui_package/art/textures/rd_ovl_abc1.tif' if i % 6 == 0 else None,
                '#ui_menu_data.hud_tex' if i % 8 == 0 else None])
ops.append(['move', 'rd_t03', 1.25, None, 1.5, None])
ops.append(['hide', 'rd_t04'])
ops.append(['bind', 'speedo_speed', '#ui_menu_data.hud_speed2', '0'])
json.dump(ops, open(os.path.join(OUT, 'ops.json'), 'w'))

lcd = B.Layout(B.stock(B.LCD, 'UILayout'))
tpl = B.Template(B.stock(B.TPL, 'UIDF'))
open(os.path.join(OUT, 'stock.idf'), 'wb').write(lcd.encode())
open(os.path.join(OUT, 'stock.ui'), 'wb').write(tpl.encode())
for op in ops:
    k, a = op[0], op[1:]
    if k == 'text':
        lcd.add_text(a[0], a[1], a[2], a[3], style=a[4], width=a[5], layer=a[6], keep_anim=a[7], halign=a[8])
    elif k == 'rect':
        lcd.add_rect(a[0], a[1], a[2], a[3], a[4], layer=a[5], like=a[6], keep_anim=a[7])
    elif k == 'label':
        tpl.add_label(a[0], a[1], a[2], like=a[3], value=a[4], colour=tuple(a[5]) if a[5] else None, visible=a[6], loc=a[7])
    elif k == 'group':
        tpl.add_group(a[0], a[1], dbentry=a[2], negate=a[3], colour=tuple(a[4]) if a[4] else None, texture=a[5], texture_db=a[6])
    elif k == 'move':
        lcd.move(a[0], x=a[1], y=a[2], sx=a[3], sy=a[4])
    elif k == 'hide':
        lcd.hide(a[0])
    elif k == 'bind':
        tpl.bind_text(a[0], a[1], a[2])
keep = B.shared_stock_elements(lcd)
B.strip_stock(lcd, tpl, keep)
B.order_widgets(tpl)
B.order_nodes(lcd, tpl)
B.archive_check(lcd.encode(), tpl.encode())
open(os.path.join(OUT, 'py.idf'), 'wb').write(lcd.encode())
open(os.path.join(OUT, 'py.ui'), 'wb').write(tpl.encode())

pkgs = []
for p in B.PKGS:
    path = os.path.join(GAME, 'Original_GameData', p)
    pkgs.append(path if os.path.exists(path) else os.path.join(GAME, p))
subprocess.run([EXE, 'selftest', 'edit', OUT, *pkgs], check=True)
bad = 0
for ext in ('idf', 'ui'):
    a = open(os.path.join(OUT, f'py.{ext}'), 'rb').read()
    b = open(os.path.join(OUT, f'rs.{ext}'), 'rb').read()
    same = a == b
    bad += not same
    print(f'{ext}: {"same" if same else "DIFFERENT"} ({len(a)} / {len(b)} bytes), keep {sorted(keep)}')
sys.exit(1 if bad else 0)
