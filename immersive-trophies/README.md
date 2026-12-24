# Immersive Podiums

Formerly Immersive Trophies. The addon id is still `sedz.immersive-trophies`.

Gives each Grand Prix its own podium trophy, based on real life versions and original designs, instead of one of the
game's generic ones. Immersive Podiums is a trophy engine: it adds trophies to the game as podium trophy types of their own
and gives each one to its track. Every other track keeps the game's trophy.

## Trophies

| Grand Prix | Track |
|---|---|
| Australia | Albert Park (`melbourne`, `melbourne24`) |
| China | Shanghai (`shanghai`) |
| Japan | Suzuka (`suzuka`) |
| Bahrain | Bahrain International Circuit (`bahrain`, `bahrain24`, `bahrain_pad`) |
| Saudi Arabia | Jeddah (`jeddah`) |
| Miami | Miami International Autodrome (`miami`) |
| Emilia Romagna | Imola (`imola`, `imola24`) |
| Canada | Montreal (`montreal`) |
| Monaco | Circuit de Monaco (`monaco`) |
| Madrid | Madring (`madrid`) |
| Spain | Barcelona-Catalunya (`catalunya`) |
| Britain | Silverstone (`silverstone`, `silverstone_reverse`, `silverstone_int`) |
| Austria | Red Bull Ring (`austria`, `austria_reverse`) |
| Belgium | Spa-Francorchamps (`spa_francorchamps`) |
| France | Paul Ricard (`paul_ricard`) |
| Hungary | Hungaroring (`hungaroring`) |
| Netherlands | Zandvoort (`zandvoort`, `zandvoort_reverse`) |
| Italy | Monza (`monza`) |
| Azerbaijan | Baku (`baku`) |
| Russia | Sochi Autodrom (`sochi`, with the Sochi Autodrom track mod) |
| Germany | Hockenheim (`hockenheim`, with the Hockenheim track mod) |
| Eifel | Nurburgring (`nurburgring`, with the Nurburgring track mod) |
| Bathurst | Mount Panorama (`bathrst`, with the Mount Panorama, Bathurst track mod) |
| Portugal | Portimao (`portimao` and `portimao26`, with either Portimao track mod) |
| Turkey | Istanbul Park (`istanbul_park`, with the Istanbul Park track mod) |
| Malaysia | Sepang (`sepang`, with the Sepang track mod) |
| India | Buddh International Circuit (`delhi`, with the Delhi track mod) |
| Vietnam | Hanoi (`hanoi26`, with the Hanoi track mod by pajko) |
| Laguna Seca | WeatherTech Raceway Laguna Seca (`laguna_seca`, with the Laguna Seca track mod) |
| Road America | Road America, Elkhart Lake (`roadame`, with the Road America track mod) |
| South Korea | Korea International Circuit (`korea`, with the Korea track mod) |
| Jerez | Circuito de Jerez (`jerez`, with the Jerez track mod) |
| Singapore | Marina Bay (`singapore`) |
| United States | Circuit of the Americas (`texas`) |
| Mexico City | Autodromo Hermanos Rodriguez (`mexico`) |
| Sao Paulo | Interlagos (`brazil`) |
| Las Vegas | Las Vegas Strip Circuit (`las_vegas`) |
| Qatar | Lusail (`losail`) |
| Abu Dhabi | Yas Marina (`abu_dhabi`) |

More are added over time; each new one goes on this list. A track mod that isn't on it, such as one that ships a podium
trophy of its own (PGO International, Mugello and Kyalami do), is left as its maker built it.

- **Track makers** can ship a trophy inside their own track addon (an `immersive-trophies` folder). With Immersive
  Podiums installed, their track gets it automatically; without it, the track keeps a stock trophy. Nobody has to
  wait for this addon to be updated.

## Constructors' trophy

A different team member collects the constructors' trophy at each podium, in the winning team's kit, instead of the
same person every time. The same person stays for the whole ceremony. There are 39 faces, and the last 10 used don't
come back. On the grid and in the garage the engineer keeps the game's face.

The game sends the winning team's lead engineer to the podium. `tools\build_faces.py` adds a scene for each face to the
lead engineer files (`erp\`), and a small plugin (`native\src\podium_team_member.cpp`, built by `build_native.bat`)
picks one when a podium starts. It uses three of the launcher's named bindings
(`Game_CutSceneScript_SpawnLeadEngineer`, `Game_Scene_FindByName`, `Game_GridLeadEngineer_Initialise`), has no network
access and starts no programs. Its lines in `swofty/loader.log` start with `[immersive-podiums]`.

### Season addons

The game picks the engineer's file by the name of the team's kit. SWOFTY 2008 to 2024 and F1 1990 give their teams kit
names of their own that have no engineer file, so nobody came for the constructors' trophy and the champagne bottle moved
on its own. `assets\season_engineers.json` registers the missing names on the files of the stock teams those teams are made
from. The kit is the one the season addon gives the team's crew. A name whose addon isn't installed is never used, and
the launcher skips a name the game already has. `tools\build_engineers.py` writes the list from the installed season
addons. Other season addons work if their teams keep stock kit names or bring their own engineers.

## Trophy engine

No own offsets, nothing in the game's code: the engine adds resources to the podium archives and sets each paired
track's `trophyType` in the database.

## For players

Install Immersive Podiums, turn it on and press Play. Each trophy goes to its track automatically; there is nothing
to set up. Tracks without a trophy keep the game's.

Needs launcher 1.10.41 or later. For the Steam and EA app copies of the game: tested on Steam, not tested on the EA app
copy yet. The trophies are game files and database values, the same on both. If the launcher can't find one of the plugin's
three game functions, it leaves the plugin out: the constructors' trophy goes to the game's usual person and the trophies
stay.

## For track makers: ship your track's trophy

1. Model the trophy in Blender next to a stock one from `reference\` (see [reference/README.md](reference/README.md)
   for their sizes), texture it, and export an OBJ with its MTL and PNGs.
2. Write a `trophies.json` beside it (paths are relative to it):

   ```json
   { "trophies": [ {
       "id": "trophy_hockenheim",
       "name": "German GP",
       "grip": "trophy_modern_b",
       "source": "hockenheim_trophy.obj",
       "tracks": ["hockenheim"],
       "preview": "hockenheim_trophy.png"
   } ] }
   ```

   - `id` is the trophy type: `trophy_` and lower-case letters, digits or `_`. Make it unique, such as
     `trophy_<your track code>`. When two packs use one id, the first in load order keeps it.
   - `grip` is the stock trophy whose hand pose the winner takes it with (each trophy type has its own grip; the rest
     of the podium animation is the same for all). Pick the one closest to yours where the hand holds it, or `"none"`
     for no hand pose (as the game's own Monaco trophy). Your trophy is scaled to that trophy's height unless you give `"height"` in
     metres.
   - `offset` (optional), `[right, front]` in metres, moves the trophy sideways in the hand, seen from its front. Every
     grip closes on the model's centre line; Malaysia's twin towers use it so the winner holds one tower. Monaco's podium
     is the exception (see [Limits](#limits)): there the hand closes about 65 mm to the right of that line.
     `"offset_winner_only": true` leaves the other three trophies where they stand; it needs room for the model's
     vertices twice (Australia, Austria), unless the other three are a `second_source` trophy with
     `"constructor": "podium"` (Jerez).
   - `donor` (optional) is the stock trophy whose model layout yours takes. Leave it out: the default,
     `trophy_closed_a`, holds the most vertices (see [Limits](#limits)).
   - `tracks` are the track codes it goes to automatically.
   - `preview` (optional) is a picture for the trophy menu (not shown in 1.0, which has no Trophies page).
   - Textures come from the MTL (`map_Kd`, `map_Bump`), or from `materials` (see [Your own textures](#your-own-textures)).
3. With the game closed, build the pack into your track addon:

   ```powershell
   python tools\build_pack.py path\to\trophies.json path\to\your-track-addon\immersive-trophies
   ```

   The tools are in this addon's GitHub repository (`tools\`). They need Python 3 with numpy and Pillow, and read
   the game's stock podium archive (set `F1_25` if the game isn't
   in `E:\Steam\steamapps\common\F1 25`).
4. Recommend Immersive Podiums in your addon's `registry.json` (beside `swofty.json`; launcher 1.6 or later), so the
   Addon Browser offers it at install and it never stops Play:

   ```json
   { "recommends": [ { "id": "sedz.immersive-trophies", "for": "its podium trophy" } ] }
   ```

The pack holds your trophy's model and textures as game resources, and names any game materials it reuses (copied
from the player's own game files at build, never shipped). Players without Immersive Podiums never load it.

## How it works

- `tracks.Track_N.trophyType` (and `TrackGeneralData_0.trophyType` in each season's track data) names a podium trophy
  type: `trophy_open_a/b/c/e`, `trophy_closed_a/b`, `trophy_modern_a/b`, `trophy_monaco`, `trophy_classic_a` (no
  track uses it), and the F2 types `trophy_f2_a/b/c`.
- The game spawns the trophy by that string. The podium scene, `podiums2019.scene` (binary XML), has a scene of that
  name: one `MultipartActor` whose mesh is `eaid://environment_package/core_assets/objects/idf/trophy/<type>_01`. Each
  of the five trophy sequences (`podium2019_trophy_seq01..05`) has the winner's clip `~driver_placed_first_<type>`,
  with the hand animation made for that trophy. No type name is in the game's code, so new types work.
- A trophy model draws its geometry four times, one per model node: `trophy_1st`, `trophy_ENG` (the constructors'
  trophy), `trophy_2nd`, `trophy_3rd`. 2nd and 3rd are smaller.

At build, the launcher helper (`bin\immersive-trophies.exe`, source in `helper\`):

1. reads this addon's pack (`pack\`) and the `immersive-trophies\` folder of every enabled addon;
2. pairs each track in the profile with a trophy: one the track's own addon names for it, else one this addon names,
   else none (the code for a player's own pick is there for a later Trophies page, which 1.0 doesn't have). The launcher
   lists the tracks of the last build, so the helper also reads the op files (`track.add`) of the enabled addons: a
   track addon you just turned on gets its trophy at the first Play;
3. adds each paired trophy's resources to `cinematicspodium.erp` (its model and textures; game materials it reuses
   are copied from the game's archives), and Monaco's trophy to `cinematicspodiummonaco.erp` as well, the archive of
   Monaco's podium. The textures go in at 256 x 256; the larger sizes are loose files the game reads when it needs
   them (see [Texture streaming](#texture-streaming));
4. adds a scene and five winner's clips for each paired trophy, the clips copied from its grip trophy's, to the clean
   `podiums2019.scene` and sequences, and replaces them in all seven podium archives that carry the scene (and the two
   that carry the sequences), with TSMD size headers made from the edited files plus the stock headers' margin;
5. sets `trophyType` on each paired track's `tracks.Track` row and on its row in every season data set that sets it.
   For a base track the data sets come from `tools\track_trophies.json` (read from the stock database); for a
   modded track, from its addon's files (the base track a track package copies, and the data sets its own ops name),
   with `when` on its addon, so turning the track off drops them.

While no track is paired, no archive or database value is changed for the trophies. The scene and sequences are edited
from the launcher's clean copy of the game files at every Play.

## Model format

Read from the podium and cabinet trophies (`tools/gfxmesh.py` has the full layout):

| Buffer | Format | Contents |
|---|---|---|
| `?lod=all&vb=0` | float3, 12 bytes | position, metres, Y up, base at y = 0 |
| `?lod=all&vb=1` | half4, 8 bytes | normal (w = 0) |
| `?lod=all&vb=2` | half4, 8 bytes | tangent, w = handedness (bitangent = w x cross(normal, tangent), V up) |
| `?lod=all&vb=3` | half4, 8 bytes | UV0 and UV1, V down |
| `?lod=all&vb=4` | rgba8, 4 bytes | vertex colour; only classic_a, closed_b, modern_b, monaco, open_b |
| `?lod=all&ib=0` | u16 | triangle list, counter-clockwise front faces |

Each buffer resource has a 16-byte head (kind, stride, count, format) and the data. The mesh descriptor
(`?lod=0&mesh`, GfxMeshRes) lists the submeshes (index range, bounding sphere, material slot), the node records
(model node -> submeshes), the draws, the buffer names and the vertex elements. Its parser rebuilds all 1,958 real
meshes in the podium, cabinet, F2 car and motorbike archives byte for byte. The motorbikes addon hides car parts it
doesn't use by zeroing their whole mesh descriptor; 216 of those are all zero bytes.

The model (`?model`) keeps its bounding sphere at 0x10 and its box at 0x24; the material binding
(`.emb?context=default`) maps the mesh's slot names (`01`, `02`, ...) to materials.

## Tools

Python 3 with numpy. The game folder is `E:\Steam\steamapps\common\F1 25`; set `F1_25` for another.

```powershell
python tools\trophy.py export "<F1 25>\2025_asset_groups\animation_package\scenes\cinematics\cinematicspodium.erp" trophy_closed_a_01 closed_a.obj --instance trophy_1st
python tools\trophy.py build trophy_closed_a my_trophy.obj out --height 0.5 --material 01=eaid://...material
python tools\trophy.py selftest
```

- **export** writes an OBJ and MTL: one object per model node, one `usemtl` group per submesh, named after the material
  slot. The MTL names each slot's game material. It opens upright in Blender with the default OBJ import.
- **build** puts an OBJ (or `archive.erp:model`) into a podium trophy slot. Each `usemtl` name is a material slot. One
  model goes to all four placings and shares one index range; an OBJ whose objects are named after the donor's nodes
  keeps one per placing. When the new model fits in the donor's buffers they keep their sizes and the archive stays on
  the in-game loader; otherwise they grow and the launcher rewrites the archive into the game files. The donor,
  closed_a, holds 6,103 vertices; a custom trophy usually has more.
- **export** also writes the textures (see [Your own textures](#your-own-textures)).
- **selftest** rebuilds every mesh descriptor, then runs export -> OBJ -> build on three trophies. With the OBJ's
  `#vtg` lines every buffer comes back identical. Without them, the way a 3D program writes the file back, positions,
  normals, UVs, colours, indices and the material binding are identical. Tangents are recomputed (median cos 0.9994,
  handedness 100% the same) and so are the bounding spheres.
- **tools\build_pack.py** builds a trophy pack from a `trophies.json` (see
  [For track makers](#for-track-makers-ship-your-tracks-trophy)). `package.bat` builds this addon's own pack
  (`pack\`, from `trophies.json`) and the helper, and packs `dist\sedz.immersive-trophies.swoftyaddon`. It needs Rust
  (`winget install Rustlang.Rustup`) as well as Python.
- **tools\stream_textures.py** moves a pack's larger textures out of the archive (see
  [Texture streaming](#texture-streaming)).
- **tools\newtype.py** names a trophy's model resources after its type; **tools\bxml.py** reads and writes the
  binary XML scene and sequences and their TSMD size headers (every stock scene and sequence in the podium archive
  round-trips byte for byte, headers included). The helper does the same edits in Rust (`helper\src\bxml.rs`), and
  its output matches the Python edits byte for byte.
- **tools\track_trophies.json** lists each stock track's trophy type and the data sets that set it.

`pack\` is made from the game's own files, so it stays out of git. A trophy made from a game model (`source` naming
an archive, such as a career cabinet trophy) gets its materials and textures copied into the podium archive from the
player's own game files, so no game texture ships in the addon; its geometry does ship, as raw buffers.

## Your own textures

Each material slot (`usemtl` name) of an OBJ can use a game material or textures of your own:

- In Blender: give the material an Image Texture on Base Color (and a Normal Map node with its image, if you have
  one) and export the OBJ with materials. The build tool reads the MTL's `map_Kd` and `map_Bump` / `norm` and makes a
  material for that slot.
- Or in `trophies.json`, under the entry's `materials` (paths relative to it; see `_example`):
  `"body": {"colour": "models/body_d.png", "normal": "models/body_n.png", "surface": "metal"}`.

| Map | Game format | What to give it |
|---|---|---|
| `colour` | BC1 (54) | the base colour, any PNG |
| `normal` | BC5 (65) | a tangent-space normal map. Blender and Substance's OpenGL preset are green-up (`"normal_style": "opengl"`, the default); the game stores green-down, so the tool flips it. Leave it out for a flat surface. |
| `surface` | BC1 (52) | `"metal"` (default: the cabinet trophy's polished gold body), `"plain"` (its cloth ribbon), an `[r, g, b]` value, or a PNG. Blue is metalness (255 metal, 0 not); red and green look like occlusion and gloss. |
| `metallic`, `roughness`, `ao` | packed into `surface` | instead of `surface`: separate maps as Substance or Blender export them, each a greyscale PNG (white = 1) or a number from 0 to 1. Left out, they are 1 (metallic), 0.17 (roughness, the polished gold) and 1 (no occlusion). The tool packs them as red = AO, green = 1 - roughness, blue = metallic. A wooden edge: its part of the roughness map near white and of the metallic map black. Blender's MTL lines `map_Pm` and `map_Pr` are read too. |
| `glow` | in the material | optional: makes the material light up in its colour map's colours (black stays dark), as LEDs or neon. A level, or `{"level", "colour": [r, g, b], "self_illumination"}`. The game's LED pit-lane clock uses level 100 with self-illumination 100, its garage screens 3000. Give the lit parts their own material and colour map, so the rest of the trophy stays unlit. A glowing material is a copy of the podium's lit flag screen (`core_podium_flag_1st_a_02`, shader `object_opaque`), because the trophy shader leaves the glow out. |

Each custom material is a copy of the stock `trophy_closed_a` material (`trophy_closed_a_01_01`, shader
`object_opaque_velocity`) with its three textures swapped for new ones. `build_pack.py` writes the textures whole,
every mip down to 4 x 4, as two-fragment textures like the podium's flags, so a pack needs no loose `.mipmaps` file.
New texture names keep the stock ones' length (`pt<hash>_<track>_<slot>...`), because the material stores each path
with its length.

`trophy.py export` writes each material's colour, normal and surface maps next to the OBJ
(`<name>_textures/*.game.png`, normal maps green-up) and names them in the MTL, so the model opens textured in
Blender. Paint over a copy under a new name: a material whose maps are all `*.game.png` keeps its game material. One
with a map of its own uses all of its maps, so an export with only its colour map changed keeps the game's normal map.
Blender doesn't keep the MTL's `# surface map:` line, so after a trip through Blender the surface is `"metal"` unless
`trophies.json` names one.

`python tools\texture.py` re-encodes the stock `trophy_closed_a` cup's three maps and checks the error (0.00, 0.02 and 0.01 levels).

### Texture streaming

The podium archive holds the trophies of every track, and the game loads all of it at each podium. With whole
2048 x 2048 textures that was about 32 MB a trophy, 1.2 GB for this addon's 39. Since 1.0.42 its textures are streamed, as
every stock trophy's are: the archive keeps 256 x 256 (19 MB in all) and names a `.mipmaps` file with the 512, 1024 and
2048 sizes, which the game reads when it needs them. The textures themselves are the same, bit for bit.

`tools\stream_textures.py <pack folder> <mipmaps folder>` does it to a built pack; `package.bat` runs it on the copy it
ships. `erp\mipmaps.json` (`add-mipmaps`) puts the files in `environment_package\core_assets\objects\textures\trophy` for
as long as the addon is on. The levels are LZ4 blocks like the game's, packed by `tools\lz4pack.rs` (Rust; a build tool,
not shipped).

A track maker's pack holds one trophy, so it can keep whole textures. To stream it as well, run the tool on the pack and
add the same `add-mipmaps` op to the track addon.

### 2nd and 3rd place

The podium draws its trophy four times: the winner's, the constructors', 2nd and 3rd (smaller, as the game does).
By default all four are the same model with the same textures.

- **Own textures:** put a map named `<map>_2nd.png` and/or `_3rd.png` next to any of a material's maps: the colour,
  normal, metallic, roughness or AO map (for example `Britain_Albedo_2nd.png` beside `Britain_Albedo.png`, or
  `Britain_Normal_GL_2nd.png` for a "2" in the normal map). That place gets its own version of those maps; the ones
  without a variant are the winner's textures, shared. No extra vertices.
- **Own model:** `"second_source": "models/x/X_Podium.obj"` in the trophy's entry gives 2nd and 3rd a model of their
  own, modelled at the same scale as `source` (it is scaled with it), with `"second_materials"` as `"materials"` and the
  same `_2nd` / `_3rd` maps. Give its materials names of their own. Both models share one buffer, so together
  they stay under the vertex limit below.
- **Reflections:** `"reflections": true` on a trophy (or in one material) turns on the game's cubemap
  and screen-space reflections, which every podium trophy has off, and lowers its specular anti-aliasing (which makes
  dense or bumpy surfaces rougher), for a polished finish. An object sets each value: `cubemaps`, `ssrt`,
  `gsaa_variance` (stock 0.159), `gsaa_threshold` (stock 0.565), and `roughness`, a scale for the roughness map
  (0.5 halves it, for sharper reflections; works on metallic/roughness maps, not a ready-made surface map).
  Every trophy here has `{"roughness": 0.5}`, the porcelain Hungary and Netherlands trophies `0.8`; `false` in a
  material leaves it out (the Las Vegas LEDs, whose glow material has no reflection settings).
- **Constructors' trophy:** it is the winner's by default. `"constructor": "2nd"` (or `"3rd"`) gives it that place's
  trophy instead, for a Grand Prix with one gold trophy (Britain: the gold RAC trophy is the winner's alone).
  `"constructor": "podium"` gives it the `second_source` trophy with that model's maps without a `_2nd`/`_3rd`
  suffix (Belgium and Jerez: a gold podium trophy for the constructor, silver and bronze ones for 2nd and 3rd).
- **Podium trophy size:** a `second_source` trophy is scaled as the winner's, unless `"second_height"` gives its
  own height in metres (Belgium: a 0.42 m winner's trophy, 0.347 m podium trophies).

## Limits

- OBJ only, with triangles or polygons (fan-triangulated). The u16 index buffer reaches 65,535 vertices, and some
  donors hold the model more than once, because they draw 2nd and 3rd with smaller geometry instead of scaling it.
  The default donor, `trophy_closed_a`, holds it once; the grip doesn't count:

  | Donor | Copies | Vertices a model, at most |
  |---|---|---|
  | `trophy_closed_a`, `trophy_modern_a` | 1 | 65,535 |
  | `trophy_open_a`, `trophy_open_b`, `trophy_open_e`, `trophy_modern_b`, `trophy_classic_a` | 3 | 21,845 |
  | `trophy_open_c`, `trophy_closed_b` | 4 | 16,383 |
- Textures: power-of-two sizes up to 2048 (others are resized to the nearest). The game's own textures export at
  256 x 256, the size kept inside the archives; their larger mips are in `.2025.mipmaps` files, which `trophy.py export`
  doesn't read.
- The surface map's red and green channels are inferred (occlusion and gloss), not confirmed.
- One LOD (the podium trophies have one).
- Monaco's podium has an archive of its own (`cinematicspodiummonaco.erp`), so the trophy paired with `monaco` is
  added to that one as well. It also has handover animations of its own, made for the game's Monaco trophy, without the
  other podiums' hand poses: `grip` only sets a trophy's height there. The winner's left hand closes 0.18 to 0.25 m above
  the bottom, about 65 mm to the right of the centre line (seen from the front), in all five handovers, and the second hand supports the
  base from its left. This addon's Monaco trophy has its circuit reversed for that, like the game's own.
- Build packs with the game closed: while it runs, the game folder holds the launcher's modded podium archives, and
  `build_pack.py` stops (`trophy.stock_check`).
- A pack is built against the stock podium archive of one game build. A game update that changes the donor trophy's
  vertex layout would need the pack rebuilt; the scene and sequences don't.
- The helper is a program the launcher runs, so uploads of this addon go to Swofty's manual review.

See [TESTING.md](TESTING.md) for the in-game checks.

## License

Sedz Addon License 1.0 (see [LICENSE](LICENSE)): personal use through the Swofty launcher; no copying,
re-uploading or reuse of the addon, its tools or its trophies elsewhere without written permission. Section 9 lets
track makers use the tools to build packs of their own trophies and ship them in their own addons. The trophies
that come with Immersive Podiums may be used in other games or projects if you ask the author first and credit
them. Versions released earlier under the MIT License stay
under it.
