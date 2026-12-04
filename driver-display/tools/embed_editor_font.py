"""2.0.7: puts Titillium Web Bold (editor/fonts, SIL Open Font License) into editor/dash-editor.html as a data URL, in
<style id="lcdFont">, so the Dash Editor draws the screen text with it offline, and its race page pictures (an SVG
drawn to a canvas, which can't see the page's fonts) carry it too. Run it after changing the font file.

usage: python tools/embed_editor_font.py"""
import base64, os, re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
page = os.path.join(ROOT, 'editor', 'dash-editor.html')
font = base64.b64encode(open(os.path.join(ROOT, 'editor', 'fonts', 'TitilliumWeb-Bold.ttf'), 'rb').read()).decode()
block = ('<style id="lcdFont">/* Titillium Web Bold, (c) Accademia di Belle Arti di Urbino, SIL Open Font License 1.1 '
         '(editor/fonts/OFL-TitilliumWeb.txt) */\n'
         f"@font-face {{ font-family: 'Titillium Web'; font-weight: 700; src: url(data:font/ttf;base64,{font}) format('truetype'); }}</style>")
s = open(page, encoding='utf-8').read()
if '<style id="lcdFont">' in s:
    s = re.sub(r'<style id="lcdFont">.*?</style>', lambda m: block, s, count=1, flags=re.S)
else:
    s = s.replace('<style>', block + '\n<style>', 1)
open(page, 'w', encoding='utf-8').write(s)
print(f'embedded {len(font)} base64 characters into {page}')
