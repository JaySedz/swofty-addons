# Porting the screen build to the helper (Rust)

The launcher helper builds an imported Dash Editor layout into the wheel screen on the player's PC, so the build that
`tools/` does in Python is being ported here. Every stage is checked against the Python build's output before the next
one starts (`driver-display-helper selftest ...`; the test vectors come from `selftest/vectors.py`).

## Done

| Stage | Python | Rust | Check |
|---|---|---|---|
| UI node format (`!pkg`: .idf layouts, .ui templates) | pkgfmt.py | src/pkg.rs | all 12 built screen files read and laid out again byte for byte |
| BC7 textures, surface head, texture view | texture.py | src/texture.rs | 16 images (random, gradients, real page pictures) identical |
| Materials and material bindings | texture.py | src/texture.rs | identical to texture.material / texture.binding |
| Game archives (ERPK v3/v4, zlib / zstd fragments) | erp.py | src/erp.rs | the game's flow_race_assets_f1.erp: 545 resources, every fragment's hash identical |
| Layout converter (dd-layout-1 -> screen.json + page pictures) | layout_to_screen.py | src/convert.rs, src/img.rs | Tribute, Element Test, Ferrari 2026 and a 70-element stress layout (selftest/stress_layout.py): the same spec value for value, the same page pictures pixel for pixel (selftest/convert_cmp.py) |
| Screen file editing: Layout / Template (add_text, add_rect, move, hide, add_label, add_group, bind_text), Python's random ids and guids, shared_stock_elements, strip_stock, order_widgets, order_nodes, archive_check | build_ui.py | src/layout.rs, src/pyrand.rs | 132 edits on the game's stock lcd_display.idf and race_assets_f1.ui, then the strip / order / check steps: both files byte for byte (selftest/edit_cmp.py) |
| The screen build (grid screens): the shared parts (backdrop, marker, flag screens, chequered flag, boot screen with the team logos, NO OVERTAKING, start lights, limiter, flag strips, the car and its damage parts) and the grid screen (values, switched and shared values, live labels and label pictures, static boxes, sector / delta / mode / overtake / tyre / wear cells with rounded corners, page pictures, MGU-K boxes, own pop-up, alert and mode switch, bars, Spool Up), then the strip / order / check steps, the limits and the ops | build_ui.py main() | src/build.rs, src/text.rs | Ferrari 2026 (editor) 467 files, Tribute 378, Element Test 395: every file and the ops byte for byte, with PIL's text layers supplied (selftest/build_cmp.py records them). The helper's own text rendering (Bahnschrift Bold, hinted advances) lands within 1-2 px of PIL's; at the texture size a median 2% of a label's pixels differ noticeably |

| The launcher side (2.0.4): hello / view / event / build, the Custom screen page (Import layout file picker, Use this one, Delete), layouts in data_dir/layouts, the build at Play when Screen is Custom (files in cache_dir/custom, `erp.*` ops with cache sources, rd_tps_cust switch texture) | - | src/launcher.rs | a stand-in launcher (scratch fake_host.py) importing ferrari26-layout.json and building it: 838 ops, every source present; against the Python f26edit build every file the same except the label pictures (own text) and the name |
| The plugin: the custom screen's shared switch list read at run time from rd_tps_cust | - | native read_custom_switches | in game: not yet |

## Next

1. The in-game test of 2.0.4 (import a layout, Screen = Custom).
2. How players reach the Dash Editor (the artifact is private).

The Classic screen keeps its Python build: it is a fixed screen, not something a layout produces.

## Notes for matching Python exactly

- Python's `round(x)` rounds halves to even (`f64::round_ties_even`); `round(x, 1)` rounds the exact value to one
  decimal (Rust's `{:.1}` formatting does the same).
- PIL's `ImageDraw.rectangle` includes both edges and cuts fractional edges toward zero (2.6 .. 10.6 fills 2 .. 10).
- PIL's Lanczos resize is ported from libImaging/Resample.c (22-bit fixed-point coefficients, C's toward-zero casts).
- Rounded grey boxes use one corner rule in both languages (a pixel is in when its centre is inside the corner's
  circle): `rounded_box` in layout_to_screen.py and `rounded_rect` in img.rs. PIL's own rounded_rectangle draws
  corners with its ellipse routine, so the Python converter doesn't use it.
- RGB pictures turn grey with PIL's luma: `(R*19595 + G*38470 + B*7471 + 0x8000) >> 16`.
- The build's widget ids and node guids come from `random.Random(0x5ED2)` in call order: pyrand.rs is Python's MT19937
  (int seeding through init_by_array, getrandbits built from 32-bit words, least significant first) and its uuid4 text.
  The template matching byte for byte after 132 edits shows the sequence lines up.
- A mesh's `extentsmin` / `extentsmax` are vec4 values, not vec3.
- The build reads the screen spec's maps in file order (serde_json's preserve_order): the colour maps' order decides
  which widget is made first, so the random ids.
- Pictures that never depend on a layout and come from PIL's drawing are carried in helper/assets (the start lights'
  disc, Spool Up's two words; selftest/make_assets.py makes them); the car art is carried from art/car.
- The rounded cells in tools/build_ui.py use layout_to_screen.rounded_box too (2.0.4), not PIL's rounded_rectangle.
- Text: PIL's size is pixels per em (ab_glyph's scale is the ascent-to-descent height); FreeType's hinting rounds each
  advance to whole pixels; glyphs are combined by the brighter pixel, then laid over in white with DIV255 rounding.
