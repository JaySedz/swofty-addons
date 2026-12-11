//! The wheel screen built from a screen spec (screen.json format 2) and its page pictures, ported from
//! tools/build_ui.py's main() for the grid screens (the Classic screen's own block is not here: it keeps its Python
//! build). The steps run in the Python's order, which sets the node order and the random id sequence.

use crate::erp;
use crate::img::{self, Gray};
use crate::layout::{self, Layout, Template, get_param};
use crate::pkg::{self, Node};
use crate::pyrand::PyRandom;
use crate::text::TextDraw;
use crate::texture;
use serde_json::{Value, json};
use std::collections::{BTreeSet, HashMap};

pub const PKGS: [&str; 2] = ["2025_asset_groups/ui_package/flow_race_assets_f1.erp", "2025_asset_groups/ui_package/flow_options.erp"];
pub const LCD: &str = "eaid://ui_package/art/osd/components/steering_lcd_display/lcd_display.idf";
pub const TPL: &str = "eaid://ui_package/templates/race_assets_f1.ui";
const CLIP_LIKE: &str = "eaid://ui_package/art/osd/components/steering_lcd_display/lcd_display.idf/info_lap_time?context=animation";
// 2.2.6: the deployment bar's holder, its clip and the layout's animation string table (tools/build_ui.py deploy_bar)
const DEP_NODE: &str = "rd_dep_anim";
const DEP_RES: &str = "eaid://ui_package/art/osd/components/steering_lcd_display/lcd_display.idf/rd_dep_anim?context=animation";
const DEP_STOCK: &str = "eaid://ui_package/art/osd/components/steering_lcd_display/lcd_display.idf/dep_anim?context=animation";
const ANST_RES: &str = "eaid://ui_package/art/osd/components/steering_lcd_display/lcd_display.idf?context=animstringtable&file=0";
const STOCK_MATERIAL: &str = "eaid://ui_package/art/materials/lcd_default.material";
const LOGO_FROM: &str = "2025_asset_groups/ui_package/flow_frontend.erp";
const LOGO_SOURCE: &str = "eaid://ui_package/art/texture_arrays/overrides.uidb/overrides.team_logos.f1_2026.texarray.image";
const LOGO_IMAGE: &str = "eaid://ui_package/art/textures/rd_team_logos.tif.image";
const H: &str = "#ui_menu_data.hud_rdash_";
const MAT_DIR: &str = "eaid://ui_package/art/osd/materials/steering_lcd_display/";
const EMB_DIR: &str = "eaid://ui_package/art/osd/components/steering_lcd_display/";
const WHITE_VIEW: &str = "eaid://ui_package/art/textures/rd_ovl_wht0.tif";
const QUAD: &str = "mod_1_icon_bg";
const SLOT: &str = "mod_icon_bg";
const TEXT_SCALE_MAX: f64 = 1.9;
// 2.3.4: the game keeps the screen's top-level node count in one byte (modulo 256) and walks it with a 256-entry stack:
// a remainder near 256 made it abort (a custom layout of 753 nodes = 241); build_ui.pad_top_level
const TOP_MOD_MAX: usize = 160;
const TOP_PAD_TO: usize = 8;
const KM: f64 = 1670.0 / 1280.0;
const WHITE: [u8; 3] = [240, 240, 240];
const L_BACK: i32 = 50;
const L_SHAPE: i32 = 55;
const L_PART: i32 = 56;
const L_TEXT: i32 = 60;
const L_POP: i32 = 64;
const L_POPTEXT: i32 = 66;
const L_FULL: i32 = 70;
const TP_ST: &str = "rqsdept";
const MODDED: [&[u8]; 4] = [b"rd_backdrop", b"rdash_", b"wd_popup", b"wd_rpm"];

/// The car art (art/car): the damage parts' and fixed parts' pictures, carried in the helper.
const CAR_ART: &[(&str, &[u8])] = &[
    ("aero_vanes_left", include_bytes!("../../art/car/aero_vanes_left.png")),
    ("aero_vanes_right", include_bytes!("../../art/car/aero_vanes_right.png")),
    ("brake_front_left", include_bytes!("../../art/car/brake_front_left.png")),
    ("brake_front_right", include_bytes!("../../art/car/brake_front_right.png")),
    ("brake_rear_left", include_bytes!("../../art/car/brake_rear_left.png")),
    ("brake_rear_right", include_bytes!("../../art/car/brake_rear_right.png")),
    ("chassis_and_nose", include_bytes!("../../art/car/chassis_and_nose.png")),
    ("cockpit_halo", include_bytes!("../../art/car/cockpit_halo.png")),
    ("engine_cover", include_bytes!("../../art/car/engine_cover.png")),
    ("floor_edge_left", include_bytes!("../../art/car/floor_edge_left.png")),
    ("floor_edge_right", include_bytes!("../../art/car/floor_edge_right.png")),
    ("front_wing_left", include_bytes!("../../art/car/front_wing_left.png")),
    ("front_wing_right", include_bytes!("../../art/car/front_wing_right.png")),
    ("gearbox", include_bytes!("../../art/car/gearbox.png")),
    ("rear_diffuser", include_bytes!("../../art/car/rear_diffuser.png")),
    ("rear_wing", include_bytes!("../../art/car/rear_wing.png")),
    ("sidepod_inlet_left", include_bytes!("../../art/car/sidepod_inlet_left.png")),
    ("sidepod_inlet_right", include_bytes!("../../art/car/sidepod_inlet_right.png")),
    ("sidepod_left", include_bytes!("../../art/car/sidepod_left.png")),
    ("sidepod_right", include_bytes!("../../art/car/sidepod_right.png")),
    ("suspension", include_bytes!("../../art/car/suspension.png")),
    ("tyre_front_left", include_bytes!("../../art/car/tyre_front_left.png")),
    ("tyre_front_right", include_bytes!("../../art/car/tyre_front_right.png")),
    ("tyre_rear_left", include_bytes!("../../art/car/tyre_rear_left.png")),
    ("tyre_rear_right", include_bytes!("../../art/car/tyre_rear_right.png")),
];
const CIRCLE_PNG: &[u8] = include_bytes!("../assets/circle.png");
const SPOOL_C_PNG: &[u8] = include_bytes!("../assets/spool_c.png");
const SPOOL_F_PNG: &[u8] = include_bytes!("../assets/spool_f.png");

/// The game files the build reads.
pub struct GameFiles {
    pub stock_lcd: Vec<u8>,
    pub stock_tpl: Vec<u8>,
    pub clip_frags: usize,
    pub stock_material: Vec<u8>,
    pub logo_keys: Vec<String>,
    /// 2.2.6: the stock dep_anim clip (temp, syst) and the layout's animation string table
    pub dep_clip: Vec<Vec<u8>>,
    pub anst: Vec<u8>,
    /// each of PKGS: its UILayout and UIDF resources (name, type, data)
    pub archives: Vec<(String, Vec<(String, String, Vec<u8>)>)>,
}

fn find(f: &[u8], resource: &str, rtype: &str) -> Result<Option<Vec<Vec<u8>>>, String> {
    for e in erp::entries(f)? {
        if e.name == resource && e.rtype == rtype {
            let mut out = Vec::new();
            for fr in &e.frags {
                out.push(erp::fragment(f, fr)?);
            }
            return Ok(Some(out));
        }
    }
    Ok(None)
}

impl GameFiles {
    /// From the launcher's clean copies of the game's archives (`original`: a game-relative path to the file's clean
    /// copy): the stock screen files from the race assets archive as they ship, nothing a dash addon wrote.
    pub fn from_originals(original: &mut dyn FnMut(&str) -> Result<std::path::PathBuf, String>) -> Result<GameFiles, String> {
        let rd = |p: &std::path::Path| std::fs::read(p).map_err(|e| format!("{}: {e}", p.display()));
        let race = rd(&original(PKGS[0])?)?;
        let one = |res: &str, t: &str| -> Result<Vec<Vec<u8>>, String> { find(&race, res, t)?.ok_or(format!("{res} not found")) };
        let stock_lcd = one(LCD, "UILayout")?.remove(0);
        let stock_tpl = one(TPL, "UIDF")?.remove(0);
        let clip = one(CLIP_LIKE, "AnimClip")?;
        let stock_material = one(STOCK_MATERIAL, "GfxMaterialRes")?.remove(0);
        let dep_clip = one(DEP_STOCK, "AnimClip")?;
        let anst = one(ANST_RES, "ACStringTable")?.remove(0);
        let db = rd(&original("2025_asset_groups/ui_package/databases.erp")?)?;
        let logo_keys = logo_keys(&db)?;
        let mut archives = Vec::new();
        for p in PKGS {
            let f = if p == PKGS[0] { race.clone() } else { rd(&original(p)?)? };
            archives.push((p.to_owned(), ui_resources(&f)?));
        }
        Ok(GameFiles { stock_lcd, stock_tpl, clip_frags: clip.len(), stock_material, logo_keys, dep_clip, anst, archives })
    }

    /// As the Python build reads them: stock() (the live package unless a dash addon wrote into it, then the clean
    /// copy kept in `cache`, then Original_GameData), stock_frags() (Original_GameData first), the logo keys from
    /// databases.erp's overrides.uidb, and the two archives (Original_GameData first).
    pub fn load(game: &std::path::Path, cache: &std::path::Path) -> Result<GameFiles, String> {
        let rd = |p: &std::path::Path| std::fs::read(p).map_err(|e| format!("{}: {e}", p.display()));
        let orig = game.join("Original_GameData");
        let stock = |resource: &str, rtype: &str| -> Result<Vec<u8>, String> {
            let short = resource.rsplit('/').next().unwrap();
            for base in [Some(game.to_path_buf()), None, Some(orig.clone())] {
                match base {
                    None => {
                        let c = cache.join(short);
                        if c.exists() {
                            return rd(&c);
                        }
                    }
                    Some(b) => {
                        let p = b.join(PKGS[0]);
                        if !p.exists() {
                            continue;
                        }
                        if let Some(fr) = find(&rd(&p)?, resource, rtype)? {
                            let data = fr.into_iter().next().unwrap();
                            if MODDED.iter().any(|m| data.windows(m.len()).any(|w| w == *m)) {
                                continue;
                            }
                            return Ok(data);
                        }
                    }
                }
            }
            Err(format!("{resource} not found"))
        };
        let stock_frags = |resource: &str, rtype: &str| -> Result<Vec<Vec<u8>>, String> {
            for b in [orig.clone(), game.to_path_buf()] {
                let p = b.join(PKGS[0]);
                if p.exists() {
                    if let Some(fr) = find(&rd(&p)?, resource, rtype)? {
                        return Ok(fr);
                    }
                }
            }
            Err(format!("{resource} not found"))
        };
        let stock_lcd = stock(LCD, "UILayout")?;
        let stock_tpl = stock(TPL, "UIDF")?;
        let clip = stock_frags(CLIP_LIKE, "AnimClip")?;
        if clip.len() != 2 || clip[1].len() != 216 {
            return Err("the stock colour clip isn't the one the build knows".into());
        }
        let stock_material = stock_frags(STOCK_MATERIAL, "GfxMaterialRes")?.remove(0);
        let dep_clip = stock_frags(DEP_STOCK, "AnimClip")?;
        let anst = stock_frags(ANST_RES, "ACStringTable")?.remove(0);
        // the 2026 team logo set's keys in slice order
        let db = rd(&game.join("2025_asset_groups").join("ui_package").join("databases.erp"))?;
        let logo_keys = logo_keys(&db)?;
        let mut archives = Vec::new();
        for p in PKGS {
            let path = if orig.join(p).exists() { orig.join(p) } else { game.join(p) };
            archives.push((p.to_owned(), ui_resources(&rd(&path)?)?));
        }
        Ok(GameFiles { stock_lcd, stock_tpl, clip_frags: clip.len(), stock_material, logo_keys, dep_clip, anst, archives })
    }
}

/// The 2026 team logo set's keys in slice order, from databases.erp's overrides.uidb.
fn logo_keys(db: &[u8]) -> Result<Vec<String>, String> {
    let mut root = None;
    for e in erp::entries(db)? {
        if e.name.ends_with("/overrides.uidb") {
            let mut all = Vec::new();
            for fr in &e.frags {
                all.extend(erp::fragment(db, fr)?);
            }
            root = Some(pkg::read(&all)?);
            break;
        }
    }
    let root = root.ok_or("overrides.uidb not found in databases.erp")?;
    fn child<'a>(c: &'a Node, name: &str) -> Option<&'a Node> {
        match c.as_dict()?.get("Contents")? {
            Node::Dict(d) => d.get(name),
            Node::List(l) => l.items.iter().find(|x| x.as_dict().and_then(|d| d.get("Name")).and_then(Node::as_str) == Some(name)),
            _ => None,
        }
    }
    let group = root.as_dict().and_then(|d| d.get("overrides")).and_then(|o| child(o, "team_logos")).and_then(|t| child(t, "f1_2026"))
        .ok_or("the 2026 team logo set isn't in overrides.uidb")?;
    Ok(group.as_dict().and_then(|d| d.get("Contents")).and_then(Node::as_list).ok_or("no logo list")?
        .items.iter().filter_map(|e| e.as_dict().and_then(|d| d.get("Name")).and_then(Node::as_str).map(str::to_owned)).collect())
}

/// An archive's UILayout and UIDF resources (name, type, first fragment).
fn ui_resources(f: &[u8]) -> Result<Vec<(String, String, Vec<u8>)>, String> {
    let mut res = Vec::new();
    for e in erp::entries(f)? {
        if e.rtype == "UILayout" || e.rtype == "UIDF" {
            let data = erp::fragment(f, &e.frags[0])?;
            res.push((e.name, e.rtype, data));
        }
    }
    Ok(res)
}

pub struct Built {
    pub lcd: Vec<u8>,
    pub tpl: Vec<u8>,
    /// tex/* files, keyed by their path (outp/tex/<name>)
    pub files: Vec<(String, Vec<u8>)>,
    pub ops: Vec<Value>,
    pub tp_shared: Vec<[String; 3]>,
    pub report: Vec<String>,
}

fn x_(px: f64) -> f64 { (px - 835.0) * 0.003066 }
fn y_(py: f64) -> f64 { (471.0 - py) * 0.003185 }
fn w_(px: f64) -> f64 { px * 0.003066 }
fn m_(v: f64) -> f64 { v * KM }
fn centred(x: f64, width: f64, scale: f64) -> f64 { x - width * (scale - 1.0) / 2.0 }

fn f(v: &Value) -> f64 {
    v.as_f64().unwrap_or(0.0)
}
fn rgb3(v: &Value) -> Option<[u8; 3]> {
    let a = v.as_array()?;
    Some([a.first()?.as_u64()? as u8, a.get(1)?.as_u64()? as u8, a.get(2)?.as_u64()? as u8])
}
fn rect4(v: &Value) -> [f64; 4] {
    let a = v.as_array().map(|a| a.iter().map(f).collect::<Vec<_>>()).unwrap_or_default();
    [a[0], a[1], a[2], a[3]]
}
fn pyround(x: f64) -> f64 {
    x.round_ties_even()
}
/// Python's round(x, 1)
fn pyround1(x: f64) -> f64 {
    format!("{x:.1}").parse().unwrap()
}
/// json.dumps(v, sort_keys=True), for grouping by colours
fn sorted_json(v: &Value) -> String {
    match v {
        Value::Object(m) => {
            let mut ks: Vec<&String> = m.keys().collect();
            ks.sort();
            format!("{{{}}}", ks.iter().map(|k| format!("{:?}: {}", k, sorted_json(&m[*k]))).collect::<Vec<_>>().join(", "))
        }
        Value::Array(a) => format!("[{}]", a.iter().map(sorted_json).collect::<Vec<_>>().join(", ")),
        _ => v.to_string(),
    }
}

struct B<'a> {
    lcd: Layout,
    tpl: Template,
    rng: PyRandom,
    outp: String,
    files: Vec<(String, Vec<u8>)>,
    textures: Vec<(String, &'static str, Vec<String>)>,
    materials: Vec<(String, &'static str, Vec<String>)>,
    bindings: Vec<(String, &'static str, Vec<String>)>,
    boot_extra: Vec<(String, &'static str, Vec<String>)>,
    tex_same: HashMap<(usize, usize, usize, usize, Vec<u8>), String>,
    tex_crop: HashMap<String, [f64; 4]>,
    quad_mats: HashMap<Vec<u8>, String>,
    box_palette: Vec<[u8; 3]>,
    stock_material: &'a [u8],
    tp_combos: BTreeSet<String>,
    /// 2.3.10: the spec's live_scale (a Dash Editor screen drawn in the game's font): live text (not the gear) scaled
    /// by it, as the game draws it bigger than 1.1 x the cap asked for
    live_scale: f64,
    /// 2.2.6: the deployment bar was built (its string table and clip join the ops)
    dep_built: bool,
}

impl B<'_> {
    fn put_file(&mut self, rel: String, data: Vec<u8>) {
        match self.files.iter_mut().find(|(r, _)| *r == rel) {
            Some(e) => e.1 = data,
            None => self.files.push((rel, data)),
        }
    }

    /// text(): one copy (the grid screens), its label widget.
    #[allow(clippy::too_many_arguments)]
    fn text(&mut self, name: &str, px: f64, py: f64, dbentry: &str, colour: Option<[u8; 3]>, scale: f64, style: &str, wpx: f64,
            value: &str, visible: Option<&str>, layer: Option<i32>) -> Result<(), String> {
        let vis = visible.map(str::to_owned).unwrap_or_else(|| format!("{H}all"));
        let w = w_(wpx);
        self.lcd.add_text(name, "speedo_value", centred(x_(px), w, scale), y_(py), Some(style), Some(w), Some(layer.unwrap_or(L_TEXT)), false, None, &mut self.rng)?;
        if scale != 1.0 {
            self.lcd.move_node(name, None, None, Some(scale), Some(scale))?;
        }
        let c: Option<Vec<u8>> = colour.map(|c| c.to_vec());
        self.tpl.add_label(&format!("{name}_w"), name, dbentry, "speedo_speed", value, c.as_deref(), Some(&vis), false, &mut self.rng)
    }

    fn texture_files(&mut self, tag: &str, image_view: Option<(&str, u32)>, w: usize, h: usize, alpha: &[u8]) -> String {
        let view_res = format!("eaid://ui_package/art/textures/{tag}.tif");
        let image_res = format!("{view_res}.image");
        let rel = format!("{}/tex/{tag}", self.outp);
        let _ = image_view;
        self.put_file(format!("{rel}.head"), texture::surface_head(w as u32, h as u32));
        self.put_file(format!("{rel}.pixels"), texture::bc7_white(alpha, w, h));
        self.put_file(format!("{rel}.view"), texture::view(&image_res, None));
        self.textures.push((image_res, "GfxSurfaceRes", vec![format!("{rel}.head"), format!("{rel}.pixels")]));
        self.textures.push((view_res.clone(), "GfxSRVResource", vec![format!("{rel}.view")]));
        view_res
    }

    /// car_texture(): a car part's texture, cropped to its shape (2 px spare, 4 px blocks), and its box.
    fn car_texture(&mut self, stem: &str) -> Result<(String, String, [f64; 4]), String> {
        let png = CAR_ART.iter().find(|(s, _)| *s == stem).ok_or(format!("no car art {stem}"))?.1;
        let alpha = img::decode_png_alpha(png)?;
        let (bx0, by0, bx1, by1) = alpha.bbox().ok_or("an empty car part")?;
        let (x0, y0) = (bx0.saturating_sub(2), by0.saturating_sub(2));
        let (w, h) = ((bx1 + 2 - x0 + 3) / 4 * 4, (by1 + 2 - y0 + 3) / 4 * 4);
        let crop = alpha.crop(x0 as i64, y0 as i64, (x0 + w) as i64, (y0 + h) as i64);
        let tag = format!("rd_car_p_{:02}", self.textures.len() / 2);
        let view_res = self.texture_files(&tag, None, w, h, &crop.px);
        Ok((tag, view_res, [x0 as f64, y0 as f64, (x0 + w) as f64, (y0 + h) as f64]))
    }

    /// overlay_texture(): a full-canvas picture (1672 x 944, halved; or 836 x 472) cropped to what it draws (4 px
    /// blocks); a picture identical to one made already is that one's texture.
    fn overlay_texture(&mut self, tag: &str, alpha: &Gray) -> Result<String, String> {
        if tag.len() != 11 {
            return Err(format!("texture tag {tag} isn't 11 characters"));
        }
        let a = if (alpha.w, alpha.h) == (1672, 944) { alpha.resize(836, 472) } else { alpha.clone() };
        let (tw, th) = (a.w, a.h);
        let bb = a.bbox().unwrap_or((0, 0, 4, 4));
        let (cx0, cy0) = (bb.0 / 4 * 4, bb.1 / 4 * 4);
        let (cx1, cy1) = (tw.min(bb.2.div_ceil(4) * 4), th.min(bb.3.div_ceil(4) * 4));
        let crop = a.crop(cx0 as i64, cy0 as i64, cx1 as i64, cy1 as i64);
        let key = (cx0, cy0, cx1, cy1, crop.px.clone());
        if let Some(v) = self.tex_same.get(&key) {
            return Ok(v.clone());
        }
        let view_res = format!("eaid://ui_package/art/textures/{tag}.tif");
        self.tex_same.insert(key, view_res.clone());
        self.tex_crop.insert(view_res.clone(), [cx0 as f64 / tw as f64, cy0 as f64 / th as f64, cx1 as f64 / tw as f64, cy1 as f64 / th as f64]);
        self.texture_files(tag, None, cx1 - cx0, cy1 - cy0, &crop.px);
        Ok(view_res)
    }

    fn white_texture(&mut self) -> String {
        if !self.textures.iter().any(|t| t.0 == WHITE_VIEW) {
            self.texture_files("rd_ovl_wht0", None, 8, 8, &[255u8; 64]);
        }
        WHITE_VIEW.to_owned()
    }

    /// car_quad(): a quad over box drawing the texture in colour, shown by the leaf visible.
    fn car_quad(&mut self, name: &str, view_res: &str, bx: [f64; 4], colour: [u8; 3], visible: Option<&str>, layer: i32) -> Result<(), String> {
        self.car_quad_in(name, view_res, bx, colour, visible, layer, None)
    }

    /// 2.1.7: car_quad under a parent node (shown only while the parent's switch shows it too)
    #[allow(clippy::too_many_arguments)]
    fn car_quad_in(&mut self, name: &str, view_res: &str, bx: [f64; 4], colour: [u8; 3], visible: Option<&str>, layer: i32,
                   parent: Option<&str>) -> Result<(), String> {
        let mut colour = colour;
        if view_res == WHITE_VIEW {
            match self.box_palette.iter().find(|p| (0..3).map(|i| (colour[i] as i32 - p[i] as i32).abs()).max().unwrap() <= 10) {
                None => self.box_palette.push(colour),
                Some(p) => colour = *p,
            }
        }
        let [mut x0, mut y0, mut x1, mut y1] = bx;
        if let Some([f0, g0, f1, g1]) = self.tex_crop.get(view_res).copied() {
            let (w, h) = (bx[2] - bx[0], bx[3] - bx[1]);
            (x0, y0, x1, y1) = (bx[0] + f0 * w, bx[1] + g0 * h, bx[0] + f1 * w, bx[1] + g1 * h);
        }
        let mat = texture::material(self.stock_material, view_res, &colour, false)?;
        let emb_res = match self.quad_mats.get(&mat) {
            Some(e) => e.clone(),
            None => {
                let mat_res = format!("{MAT_DIR}{name}.material");
                let emb_res = format!("{EMB_DIR}{name}.emb?context=default");
                let (mrel, erel) = (format!("{}/tex/{name}.material", self.outp), format!("{}/tex/{name}.emb", self.outp));
                self.put_file(mrel.clone(), mat.clone());
                self.put_file(erel.clone(), texture::binding(&[(SLOT.to_owned(), mat_res.clone())]));
                self.materials.push((mat_res, "GfxMaterialRes", vec![mrel]));
                self.bindings.push((emb_res.clone(), "GfxMatBindRes", vec![erel]));
                self.quad_mats.insert(mat, emb_res.clone());
                emb_res
            }
        };
        self.lcd.add_rect(name, x_(x0), y_(y1), w_(x1 - x0), y_(y0) - y_(y1), layer, Some(QUAD), false, &mut self.rng)?;
        set_material(self.lcd.node_mut(name)?, &emb_res);
        let path = match parent {
            Some(p) => {
                self.lcd.reparent(name, p)?;
                format!("{p}/{name}")
            }
            None => name.to_owned(),
        };
        self.tpl.add_group(&format!("{name}_group"), &[&path], visible, false, None, None, None, &mut self.rng)
    }

    fn boxq(&mut self, name: &str, b: [f64; 4], colour: [u8; 3], visible: Option<&str>, layer: Option<i32>) -> Result<(), String> {
        let wt = self.white_texture();
        self.car_quad(name, &wt, b, colour, visible, layer.unwrap_or(L_PART))
    }

    fn tp_vis(&mut self, states: &str) -> String {
        let s: String = TP_ST.chars().filter(|c| states.contains(*c)).collect();
        self.tp_combos.insert(s.clone());
        format!("{H}tp_{s}")
    }

    #[allow(clippy::too_many_arguments)]
    fn tp_text(&mut self, name: &str, x: f64, y: f64, leaf: Option<&str>, vis: &str, cap: f64, align: &str, style: &str,
               colour: Option<[u8; 3]>, layer: Option<i32>, value: &str) -> Result<(), String> {
        let size = cap / if style == "OSD_80_bold" { 0.88 } else { 1.1 };
        let mut scale = if style == "OSD_80_bold" { m_(size) / 250.0 } else { size / 34.0 * self.live_scale };
        scale = scale.min(TEXT_SCALE_MAX);
        let lw = w_(900.0);
        let left = if align == "centre" { centred(x_(m_(x)), lw, scale) } else { x_(m_(x)) };
        self.lcd.add_text(name, "speedo_value", left, y_(m_(y)), Some(style), Some(lw), Some(layer.unwrap_or(L_TEXT)), false,
                          if align == "centre" { None } else { Some("left") }, &mut self.rng)?;
        if scale != 1.0 {
            self.lcd.move_node(name, None, None, Some(scale), Some(scale))?;
        }
        let db = match leaf {
            Some(l) if l.starts_with('#') => l.to_owned(),
            Some(l) if l.starts_with('@') => l[1..].to_owned(),
            Some(l) => format!("{H}{l}"),
            None => format!("{H}none"),
        };
        let c: Option<Vec<u8>> = colour.map(|c| c.to_vec());
        self.tpl.add_label(&format!("{name}_w"), name, &db, "speedo_speed", value, c.as_deref(), Some(vis), db == "speed_unit", &mut self.rng)
    }

    fn tp_box(&mut self, name: &str, r: [f64; 4], colour: [u8; 3], vis: &str, layer: i32) -> Result<(), String> {
        let wt = self.white_texture();
        self.car_quad(name, &wt, [m_(r[0]), m_(r[1]), m_(r[2]), m_(r[3])], colour, Some(vis), layer)
    }
}

impl B<'_> {
    /// 2.2.6: the deployment-left bar over (x0, y0, x1, y1), canvas px (tools/build_ui.py deploy_bar, the same steps in
    /// the same order): a holder at the bar's bottom left playing our clip (its height 0.001..1) to the game's
    /// ers_deploy_left, a box of the bar's colour in it.
    #[allow(clippy::too_many_arguments)]
    fn deploy_bar(&mut self, game: &GameFiles, x0: f64, y0: f64, x1: f64, y1: f64, colour: [u8; 3], visible: Option<&str>,
                  layer: i32) -> Result<(), String> {
        let src = self.lcd.node("dep_anim")?.clone();
        let pz = match src.as_dict().and_then(|d| d.get("position")) { Some(Node::Vec3(v)) => v[2], _ => 0.0 };
        let mut n = src;
        {
            let dd = n.as_dict_mut().unwrap();
            dd.set("name", Node::Str(DEP_NODE.into()));
            dd.set("elementId", Node::U32(crate::pyrand::djb2(DEP_NODE)));
            dd.set("children", Node::List(pkg::List { flags: 0, items: vec![] }));
            dd.set("anims", Node::List(pkg::List { flags: 0, items: vec![
                Node::Dict(pkg::Dict { flags: 1, items: vec![("asset".into(), Node::Str(DEP_RES.into()))] })] }));
        }
        layout::set_param(&mut n, "guid", Node::Str(self.rng.uuid4()));
        let (px, py) = (x_(x0), y_(y1));
        {
            let dd = n.as_dict_mut().unwrap();
            dd.set("position", Node::Vec3([px as f32, py as f32, pz, 0.0]));
            dd.set("scale", Node::Vec3([1.0, 1.0, 1.0, 0.0]));
        }
        self.lcd.add_node(n)?;
        let wt = self.white_texture();
        self.car_quad_in("rd_dep_bar", &wt, [x0, y0, x1, y1], colour, None, layer, Some(DEP_NODE))?;
        // its spot from the holder's corner, worked out as add_rect does (before the f32 rounding)
        let q = self.lcd.node(QUAD)?;
        let g = match q.as_dict().and_then(|d| d.get("geoms")) { Some(Node::List(l)) => l.items[0].clone(), _ => return Err("no geoms".into()) };
        let ext = |k: &str| match g.as_dict().and_then(|d| d.get(k)) { Some(Node::Vec4(v)) | Some(Node::Vec3(v)) => *v, _ => [0.0; 4] };
        let (mn, mx) = (ext("extentsmin"), ext("extentsmax"));
        let (w, h) = (w_(x1 - x0), y_(y0) - y_(y1));
        let (sx, sz) = (w / (mx[0] as f64 - mn[0] as f64), h / (mx[2] as f64 - mn[2] as f64));
        let (cx, cy) = (px - mn[0] as f64 * sx, py + mx[2] as f64 * sz);
        let c = self.lcd.node_mut("rd_dep_bar")?;
        let mut p = match c.as_dict().and_then(|d| d.get("position")) { Some(Node::Vec3(v)) => *v, _ => [0.0; 4] };
        p[0] = (cx - px) as f32;
        p[1] = (cy - py) as f32;
        c.as_dict_mut().unwrap().set("position", Node::Vec3(p));
        self.tpl.add_group(&format!("{DEP_NODE}_group"), &[DEP_NODE], visible, false, None, None, None, &mut self.rng)?;
        self.tpl.add_fraction("rd_dep_w", DEP_NODE, "ers_deploy_left", &mut self.rng)?;
        // the string table with the holder's name; the clip: the stock dep_anim's, its channels renamed to it
        let mut st = pkg::read(&game.anst)?;
        let idx = {
            let l = st.as_dict_mut().and_then(|d| d.get_mut("strings")).and_then(Node::as_list_mut).ok_or("no strings")?;
            l.items.push(Node::Str(DEP_NODE.into()));
            l.items.len() as i32 - 1
        };
        let mut sb = pkg::assemble(&st);
        sb[4..8].copy_from_slice(b"ANST");
        let mut ct = pkg::read(&game.dep_clip[0])?;
        if let Some(pks) = ct.as_dict_mut().and_then(|d| d.get_mut("packets")).and_then(Node::as_list_mut) {
            for pk in pks.items.iter_mut() {
                if let Some(chs) = pk.as_dict_mut().and_then(|d| d.get_mut("channels")).and_then(Node::as_list_mut) {
                    for ch in chs.items.iter_mut() {
                        let dd = ch.as_dict_mut().unwrap();
                        dd.set("name", Node::Str(DEP_NODE.into()));
                        dd.set("name_index", Node::I32(idx));
                    }
                }
            }
        }
        let mut tb = pkg::assemble(&ct);
        tb[4..8].copy_from_slice(b"ANIM");
        let syst = &game.dep_clip[1];
        if syst.len() != 80 {
            return Err("the stock deployment clip isn't the one the build knows".into());
        }
        let mut fl: Vec<f32> = syst.chunks(4).map(|c| f32::from_le_bytes([c[0], c[1], c[2], c[3]])).collect();
        fl[4] = px as f32;
        fl[5] = py as f32;
        fl[6] = pz;
        // empties downwards; 2.2.7: a bar wider than tall (McLaren) empties to the left, as the stock one
        fl[8..14].copy_from_slice(if x1 - x0 > y1 - y0 { &[0.001, 1.0, 1.0, 1.0, 1.0, 1.0] } else { &[1.0, 0.001, 1.0, 1.0, 1.0, 1.0] });
        let outp = self.outp.clone();
        self.put_file(format!("{outp}/lcd_anim_strings.anst"), sb);
        self.put_file(format!("{outp}/clips/rd_dep_anim.temp"), tb);
        self.put_file(format!("{outp}/clips/rd_dep_anim.syst"), fl.iter().flat_map(|v| v.to_le_bytes()).collect());
        self.dep_built = true;
        Ok(())
    }
}

fn set_material(n: &mut Node, emb: &str) {
    if let Some(Node::List(g)) = n.as_dict_mut().unwrap().get_mut("geoms") {
        g.items[0].as_dict_mut().unwrap().set("materialid", Node::Str(emb.to_owned()));
    }
}

/// The grid screen built. `spec`: screen.json; `pic`: a page picture by its file name; `sid`: the screen's id (its
/// marker texture is rd_scr_<first 4 letters>); `outp`: the files' folder in the ops (ui/<id>).
pub fn build(game: &GameFiles, spec: &Value, pic: &dyn Fn(&str) -> Result<Gray, String>, sid: &str, outp: &str,
             text: &mut TextDraw) -> Result<Built, String> {
    // 2.1.3: the pop-up and alert text sizes from their boxes (popfit.rs, as tools/pop_fit.py)
    let fitted = crate::popfit::fit(spec);
    let spec = &fitted;
    let mut b = B {
        lcd: Layout::read(&game.stock_lcd)?,
        tpl: Template::read(&game.stock_tpl)?,
        rng: PyRandom::new(0x5ED2),
        outp: outp.to_owned(),
        files: Vec::new(),
        textures: Vec::new(),
        materials: Vec::new(),
        bindings: Vec::new(),
        boot_extra: Vec::new(),
        tex_same: HashMap::new(),
        tex_crop: HashMap::new(),
        quad_mats: HashMap::new(),
        box_palette: Vec::new(),
        stock_material: &game.stock_material,
        tp_combos: BTreeSet::new(),
        live_scale: spec.get("live_scale").and_then(Value::as_f64).unwrap_or(1.0),
        dep_built: false,
    };
    let _ = game.clip_frags;
    if spec.get("kind").and_then(Value::as_str) == Some("classic") {
        return Err("the Classic screen keeps its Python build".into());
    }
    let mut report = Vec::new();
    b.lcd.add_rect("rd_backdrop", -3.0, -1.75, 6.0, 3.5, L_BACK, None, false, &mut b.rng)?;
    b.tpl.add_group("rd_backdrop_group", &["rd_backdrop"], Some(&format!("{H}none")), false, None, None, None, &mut b.rng)?;
    // the screen's marker
    let mtag: String = format!("rd_scr_{}", sid.chars().take(4).collect::<String>());
    if mtag.len() != 11 {
        return Err(format!("the screen id {sid} needs 4 letters for its marker"));
    }
    b.texture_files(&mtag, None, 8, 8, &[255u8; 64]);
    // the backdrop
    let back = [835.0 - 3.0 / 0.003066, 471.0 - 1.75 / 0.003185, 835.0 + 3.0 / 0.003066, 471.0 + 1.75 / 0.003185];
    b.boxq("rd_backdropq", back, [6, 6, 8], None, Some(L_BACK))?;
    let own_pop = spec.get("popup_text").is_some();
    let own_alert = spec.get("alert_text").is_some();
    if !own_pop || !own_alert || spec.get("sc_bar").and_then(Value::as_bool).unwrap_or(true) {
        return Err("a screen without its own pop-up, alert and no SC bar isn't built here yet".into());
    }
    // the flag screens, in the screen's flag area
    let fa_ = spec.get("flag_area").map(rect4).map(|r| r.map(|v| v * 1670.0 / 1280.0)).unwrap_or([0.0, 0.0, 1670.0, 942.0]);
    let (kt, ks) = crate::popfit::full(fa_); // 2.1.4: sized from the area (1 on a full screen)
    let fa = |x: f64, y: f64| (fa_[0] + x * (fa_[2] - fa_[0]) / 1670.0, fa_[1] + y * (fa_[3] - fa_[1]) / 942.0);
    for (tag, c) in [("red", [215, 0, 0]), ("amber", [255, 205, 0]), ("yellow", [250, 225, 0]), ("blue", [20, 100, 255]),
                     ("green", [0, 165, 60]), ("white", [235, 235, 240]), ("chq", [10, 10, 10]), ("black", [2, 2, 2])] {
        b.boxq(&format!("rd_full_{tag}"), fa_, c, Some(&format!("{H}full_{tag}")), Some(L_FULL))?;
    }
    let (a0, a1) = (fa(0.0, 300.0), fa(1670.0, 680.0));
    b.boxq("rd_chq_band", [a0.0, a0.1, a1.0, a1.1], [10, 10, 10], Some(&format!("{H}full_chq")), Some(L_FULL + 2))?;
    let l_fulltext = L_FULL + 3;
    // the boot screen: the team's logo on black
    b.boxq("rd_boot_bg", [0.0, 0.0, 1670.0, 942.0], [0, 0, 0], Some(&format!("{H}boot")), Some(L_FULL + 5))?;
    for (k, _key) in game.logo_keys.iter().enumerate() {
        for (kind, image, layer) in [("s", LOGO_IMAGE, L_FULL + 6), ("g", LOGO_SOURCE, L_FULL + 7)] {
            let tag = format!("rd_logo_{kind}{k:02}");
            let view_res = format!("eaid://ui_package/art/textures/{tag}.tif");
            let mat_res = format!("{MAT_DIR}{tag}.material");
            let emb_res = format!("{EMB_DIR}{tag}.emb?context=default");
            let base = format!("{}/tex/{tag}", b.outp);
            b.put_file(format!("{base}.view"), texture::view(image, Some(k as u32)));
            b.put_file(format!("{base}.material"), texture::material(&game.stock_material, &view_res, &[255, 255, 255], false)?);
            b.put_file(format!("{base}.emb"), texture::binding(&[("mod_icon_bg".to_owned(), mat_res.clone())]));
            b.boot_extra.push((view_res, "GfxSRVResource", vec![format!("{base}.view")]));
            b.boot_extra.push((mat_res, "GfxMaterialRes", vec![format!("{base}.material")]));
            b.boot_extra.push((emb_res.clone(), "GfxMatBindRes", vec![format!("{base}.emb")]));
            b.lcd.add_rect(&tag, x_(385.0), y_(729.0), w_(900.0), y_(213.0) - y_(729.0), layer, Some("mod_1_icon_bg"), false, &mut b.rng)?;
            set_material(b.lcd.node_mut(&tag)?, &emb_res);
            b.tpl.add_group(&format!("{tag}_group"), &[&tag], Some(&format!("{H}boot_s{k}")), false, None, None, None, &mut b.rng)?;
        }
    }
    for (tone, c) in [("dark", [10u8, 10, 10]), ("light", WHITE)] {
        let (x, y) = fa(835.0, 400.0);
        b.text(&format!("rd_full_title_{tone}"), x, y, &format!("{H}full_title"), Some(c), 1.9 * kt, "OSD_24_bold", 1500.0, "",
               Some(&format!("{H}full_{tone}")), Some(l_fulltext))?;
        let (x, y) = fa(835.0, 600.0);
        let vis = if tone == "dark" { format!("{H}full_sub_dark") } else { format!("{H}full_{tone}") };
        b.text(&format!("rd_full_sub_{tone}"), x, y, &format!("{H}full_sub"), Some(c), 0.95 * ks, "OSD_24_bold", 1500.0, "",
               Some(&vis), Some(l_fulltext))?;
    }
    // NO OVERTAKING on the amber / yellow screens, a black picture
    let mut no = Gray::new(1672, 944, 0);
    let nsize = if ks < 1.0 { 20u32.max((62.0 * ks) as u32) } else { 62 };
    let (x, y) = fa(835.0, 600.0);
    text.draw(&mut no, x, y, "NO OVERTAKING", nsize, "ms")?;
    let v = b.overlay_texture("rd_ovl_noot", &no)?;
    b.car_quad("rd_full_noot", &v, [0.0, 0.0, 1670.0, 942.0], [10, 10, 10], Some(&format!("{H}full_noot")), l_fulltext)?;
    let (x, y) = fa(835.0, 440.0);
    b.text("rd_chq_title", x, y, &format!("{H}full_title"), Some(WHITE), 1.9 * kt, "OSD_24_bold", 1500.0, "", Some(&format!("{H}full_chq_text")), Some(l_fulltext))?;
    let (x, y) = fa(835.0, 610.0);
    b.text("rd_chq_sub", x, y, &format!("{H}full_sub"), Some(WHITE), 1.6 * ks, "OSD_14_regular", 1500.0, "", Some(&format!("{H}full_chq_text")), Some(l_fulltext))?;
    // 2.2.9: on a screen with its own flag area, the formation lap, retirement, final lap and chequered flag still take
    // the whole screen (the fullw_ switches; the marker rd_fullw0 tells the plugin) (tools/build_ui.py WHOLE)
    let whole = fa_ != [0.0, 0.0, 1670.0, 942.0];
    if whole {
        for (tag, c) in [("red", [215, 0, 0]), ("amber", [255, 205, 0]), ("chq", [10, 10, 10]), ("black", [2, 2, 2])] {
            b.boxq(&format!("rd_fullw_{tag}"), [0.0, 0.0, 1670.0, 942.0], c, Some(&format!("{H}fullw_{tag}")), Some(L_FULL))?;
        }
        b.boxq("rd_chqw_band", [0.0, 300.0, 1670.0, 680.0], [10, 10, 10], Some(&format!("{H}fullw_chq")), Some(L_FULL + 2))?;
        for (tone, c) in [("dark", [10u8, 10, 10]), ("light", WHITE)] {
            b.text(&format!("rd_fullw_title_{tone}"), 835.0, 400.0, &format!("{H}full_title"), Some(c), 1.9, "OSD_24_bold", 1500.0, "",
                   Some(&format!("{H}fullw_{tone}")), Some(l_fulltext))?;
        }
        b.text("rd_fullw_sub_light", 835.0, 600.0, &format!("{H}full_sub"), Some(WHITE), 0.95, "OSD_24_bold", 1500.0, "",
               Some(&format!("{H}fullw_light")), Some(l_fulltext))?;
        b.text("rd_chqw_title", 835.0, 440.0, &format!("{H}full_title"), Some(WHITE), 1.9, "OSD_24_bold", 1500.0, "",
               Some(&format!("{H}fullw_chq_text")), Some(l_fulltext))?;
        b.text("rd_chqw_sub", 835.0, 610.0, &format!("{H}full_sub"), Some(WHITE), 1.6, "OSD_14_regular", 1500.0, "",
               Some(&format!("{H}fullw_chq_text")), Some(l_fulltext))?;
        b.texture_files("rd_fullw0", None, 8, 8, &[255u8; 64]);
    }
    // the start lights
    b.boxq("rd_lt_bg", [0.0, 0.0, 1670.0, 942.0], [0, 0, 0], Some(&format!("{H}lights")), Some(L_FULL + 5))?; // 2.1.7: under Spool Up's screens
    let (disc, _) = img::decode_png_gray(CIRCLE_PNG)?;
    let circle = b.texture_files("rd_ovl_cir0", None, disc.w, disc.h, &disc.px);
    for i in 0..5 {
        let cx = 835.0 + (i as f64 - 2.0) * 300.0;
        b.car_quad(&format!("rd_lt{}", i + 1), &circle, [cx - 120.0, 351.0, cx + 120.0, 591.0], [235, 20, 20], Some(&format!("{H}lt{}", i + 1)), L_FULL + 13)?;
    }
    for (tone, c) in [("dark", [10u8, 10, 10]), ("light", WHITE)] {
        let (x, y) = fa(835.0, 600.0);
        b.text(&format!("rd_lim_speed_{tone}"), x, y, "speed_str", Some(c), 1.6 * kt, "OSD_24_bold", 1500.0, "0",
               Some(&format!("{H}lim_{tone}")), Some(l_fulltext))?;
    }
    // the flag strips along the top and bottom edges
    let mut bars = Gray::new(836, 472, 0);
    bars.rect(15.0, 4.0, 819.0, 14.0, 255);
    bars.rect(15.0, 456.0, 819.0, 466.0, 255);
    for (tag, c) in [("yellow", [250, 210, 0]), ("blue", [20, 110, 255]), ("red", [225, 0, 0])] {
        let v = b.overlay_texture(&format!("rd_ovl_st{}0", &tag[..1]), &bars)?;
        b.car_quad(&format!("rd_strip_{tag}"), &v, [0.0, 0.0, 1670.0, 942.0], c, Some(&format!("{H}strip_{tag}")), L_POP)?;
    }
    // the chequered flag's squares
    let mut chq = Gray::new(836, 472, 0);
    for row in 0..9 {
        for col in 0..16 {
            if (row + col) % 2 == 0 {
                let r = |v: f64| v.round_ties_even();
                chq.rect(r(col as f64 * 836.0 / 16.0), r(row as f64 * 472.0 / 9.0), r((col + 1) as f64 * 836.0 / 16.0) - 1.0,
                         r((row + 1) as f64 * 472.0 / 9.0) - 1.0, 255);
            }
        }
    }
    let v = b.overlay_texture("rd_ovl_chq0", &chq)?;
    b.car_quad("rd_ovl_chq0", &v, fa_, [240, 240, 240], Some(&format!("{H}full_chq")), L_FULL + 1)?;
    if whole { // 2.2.9: the whole screen's squares (the same picture)
        b.car_quad("rd_ovl_chqw", &v, [0.0, 0.0, 1670.0, 942.0], [240, 240, 240], Some(&format!("{H}fullw_chq")), L_FULL + 1)?;
    }
    // the car: its parts fitted in the screen's car box
    let mut cb: Option<(usize, usize, usize, usize)> = None;
    for (_, png) in CAR_ART {
        if let Some(bb) = img::decode_png_alpha(png)?.bbox() {
            cb = Some(match cb {
                None => bb,
                Some(c) => (c.0.min(bb.0), c.1.min(bb.1), c.2.max(bb.2), c.3.max(bb.3)),
            });
        }
    }
    let cb = cb.ok_or("no car art")?;
    let (cb0, cb1, cb2, cb3) = (cb.0 as f64, cb.1 as f64, cb.2 as f64, cb.3 as f64);
    let car_box = spec.get("car").map(rect4).unwrap_or([140.0, 120.0, 1140.0, 440.0]);
    let [cx0, cy0, cx1, cy1] = car_box.map(|v| v * 1670.0 / 1280.0);
    let ck = ((cx1 - cx0) / (cb2 - cb0)).min((cy1 - cy0) / (cb3 - cb1));
    let cox = (cx0 + cx1) / 2.0 - ck * (cb0 + cb2) / 2.0;
    let coy = (cy0 + cy1) / 2.0 - ck * (cb1 + cb3) / 2.0;
    let sc_car = |bb: [f64; 4]| [cox + ck * bb[0], coy + ck * bb[1], cox + ck * bb[2], coy + ck * bb[3]];
    let (part_g, part_a, part_r, part_n) = ([70u8, 230, 70], [255u8, 170, 30], [245u8, 50, 50], [120u8, 120, 128]);
    let (body, susp) = ([150u8, 150, 158], [120u8, 120, 128]);
    let mut part_stems: Vec<&str> = Vec::new();
    let mut car_fixed = |b: &mut B, stem: &str, c: [u8; 3], layer: i32| -> Result<(), String> {
        let (tag, view, bx) = b.car_texture(stem)?;
        b.car_quad(&format!("{tag}_f"), &view, sc_car(bx), c, Some(&format!("{H}p1")), layer)
    };
    let car_part = |b: &mut B, stems: &mut Vec<&'static str>, stem: &'static str, key: &str, layer: i32| -> Result<(), String> {
        let (tag, view, bx) = b.car_texture(stem)?;
        stems.push(stem);
        for (c, colour) in [("g", part_g), ("a", part_a), ("r", part_r)] {
            b.car_quad(&format!("{tag}_{c}"), &view, sc_car(bx), colour, Some(&format!("{H}c{c}_{key}")), layer)?;
        }
        Ok(())
    };
    car_fixed(&mut b, "suspension", susp, 52)?;
    for side in ["left", "right"] {
        let s = |p: &str| -> &'static str { CAR_ART.iter().find(|(n, _)| *n == format!("{p}_{side}")).unwrap().0 };
        car_part(&mut b, &mut part_stems, s("floor_edge"), "floor", 53)?;
        car_part(&mut b, &mut part_stems, s("aero_vanes"), "floor", 54)?;
        car_part(&mut b, &mut part_stems, s("sidepod"), "side", 54)?;
        car_part(&mut b, &mut part_stems, s("sidepod_inlet"), "side", 55)?;
    }
    car_part(&mut b, &mut part_stems, "engine_cover", "eng", 55)?;
    car_part(&mut b, &mut part_stems, "gearbox", "gbox", 55)?;
    car_part(&mut b, &mut part_stems, "rear_diffuser", "diff", 55)?;
    car_fixed(&mut b, "chassis_and_nose", body, 55)?;
    car_fixed(&mut b, "cockpit_halo", body, 56)?;
    car_part(&mut b, &mut part_stems, "rear_wing", "rw", 56)?;
    car_part(&mut b, &mut part_stems, "front_wing_left", "fwl", 56)?;
    car_part(&mut b, &mut part_stems, "front_wing_right", "fwr", 56)?;
    for (corner, stem) in [("fl", "front_left"), ("fr", "front_right"), ("rl", "rear_left"), ("rr", "rear_right")] {
        let t = CAR_ART.iter().find(|(n, _)| *n == format!("tyre_{stem}")).unwrap().0;
        let k = CAR_ART.iter().find(|(n, _)| *n == format!("brake_{stem}")).unwrap().0;
        car_part(&mut b, &mut part_stems, t, &format!("t{corner}"), 56)?;
        car_part(&mut b, &mut part_stems, k, &format!("b{corner}"), 57)?;
    }
    // the grey base car: every damage part's shape in one texture
    let mut union = Gray::new(1672, 944, 0);
    for stem in &part_stems {
        let a = img::decode_png_alpha(CAR_ART.iter().find(|(n, _)| n == stem).unwrap().1)?;
        for y in 0..a.h.min(944) {
            for x in 0..a.w.min(1672) {
                let o = &mut union.px[y * 1672 + x];
                *o = (*o).max(a.px[y * a.w + x]);
            }
        }
    }
    let car_view = b.overlay_texture("rd_ovl_car0", &union)?;
    b.car_quad("rd_ovl_car0", &car_view, sc_car([0.0, 0.0, 1670.0, 942.0]), part_n, Some(&format!("{H}p1")), 51)?;

    // ---- the grid screen
    let pages: Vec<(String, &Value)> = spec["pages"].as_object().ok_or("no pages")?.iter().map(|(k, v)| (k.clone(), v)).collect();
    let tp_ink: [u8; 3] = spec.get("ink").and_then(rgb3).unwrap_or([16, 16, 20]);
    let allp: String = pages.iter().map(|(k, _)| k.as_str()).collect();
    if !pages.is_empty() {
        let bg = rgb3(&pages[0].1["bg"]).unwrap_or([0, 0, 0]);
        let vis = b.tp_vis(&allp);
        b.tp_box("rd_tp_bg", [0.0, 0.0, 1280.0, 720.0], bg, &vis, L_BACK + 1)?;
    }
    // the values: one widget for the pages that have it in the same place
    type VKey = (String, i64, f64, f64, String, String, Option<[u8; 3]>);
    let mut vals: Vec<(VKey, String)> = Vec::new();
    let mut sw_vals: Vec<(String, &Value)> = Vec::new();
    for (st, p) in &pages {
        for v in p["values"].as_array().into_iter().flatten() {
            if v.get("switch").map(|s| !s.is_null() && s.as_str() != Some("")).unwrap_or(false) {
                sw_vals.push((st.clone(), v));
                continue;
            }
            let col = if v["dark"].as_bool().unwrap_or(false) { Some(tp_ink) } else { v.get("colour").and_then(rgb3) };
            let k: VKey = (v["leaf"].as_str().unwrap_or("").to_owned(), pyround(f(&v["x"])) as i64, f(&v["y"]), f(&v["cap"]),
                           v["align"].as_str().unwrap_or("left").to_owned(), v["style"].as_str().unwrap_or("OSD_24_bold").to_owned(), col);
            match vals.iter_mut().find(|(kk, _)| *kk == k) {
                Some(e) => e.1.push_str(st),
                None => vals.push((k, st.clone())),
            }
        }
    }
    let mut order: Vec<usize> = (0..vals.len()).collect();
    order.sort_by(|a, c| (vals[*a].0.2, vals[*a].0.1).partial_cmp(&(vals[*c].0.2, vals[*c].0.1)).unwrap());
    for (i, ix) in order.iter().enumerate() {
        let ((leaf, x, y, cap, align, style, col), sts) = vals[*ix].clone();
        let vis = b.tp_vis(&sts);
        b.tp_text(&format!("rd_tp_v{i:02}"), x as f64, y, Some(&leaf), &vis, cap, &align, &style, col, None, "")?;
    }
    // a switch value at one place on every page: one copy a colour, on a page-agnostic leaf
    let mut shared: Vec<(String, &Value)> = Vec::new();
    for (_, v) in &sw_vals {
        if v.get("all_pages").and_then(Value::as_bool).unwrap_or(false) {
            let k = format!("{}|{}|{}|{}|{}|{}|{}", v["switch"], v["leaf"], pyround(f(&v["x"])), v["y"], v["cap"], v["align"], v["style"]);
            if !shared.iter().any(|(kk, _)| *kk == k) {
                shared.push((k, v));
            }
        }
    }
    for (i, (_, v)) in shared.iter().enumerate() {
        for (t, col) in v["colours"].as_object().unwrap() {
            let vis = format!("{H}tp_{}_{t}", v["switch"].as_str().unwrap());
            b.tp_text(&format!("rd_tp_sw{i:02}{t}"), f(&v["x"]), f(&v["y"]), v["leaf"].as_str(), &vis, f(&v["cap"]),
                      v["align"].as_str().unwrap_or("left"), v["style"].as_str().unwrap_or("OSD_24_bold"), rgb3(col), None, "")?;
        }
    }
    let sw_vals: Vec<(String, &Value)> = sw_vals.into_iter().filter(|(_, v)| !v.get("all_pages").and_then(Value::as_bool).unwrap_or(false)).collect();
    // a switch value in the same place on several pages: one copy a colour for those pages
    let mut grp: Vec<(String, Vec<(String, &Value)>)> = Vec::new();
    for (st, v) in &sw_vals {
        let k = format!("{}|{}|{}|{}|{}|{}|{}|{}", v["switch"], v["leaf"], pyround1(f(&v["x"])), f(&v["y"]), f(&v["cap"]), v["align"], v["style"], sorted_json(&v["colours"]));
        match grp.iter_mut().find(|(kk, _)| *kk == k) {
            Some(e) => e.1.push((st.clone(), *v)),
            None => grp.push((k, vec![(st.clone(), *v)])),
        }
    }
    let mut tp_shared: Vec<[String; 3]> = Vec::new();
    let mut singles: Vec<(String, &Value)> = Vec::new();
    for (i, (_, lst)) in grp.iter().enumerate() {
        if lst.len() == 1 {
            singles.push(lst[0].clone());
            continue;
        }
        let v = lst[0].1;
        let combo: String = TP_ST.chars().filter(|c| lst.iter().any(|(st, _)| st.contains(*c))).collect();
        let sw = v["switch"].as_str().unwrap();
        for (t, col) in v["colours"].as_object().unwrap() {
            let vis = format!("{H}tp{combo}_{sw}_{t}");
            b.tp_text(&format!("rd_tp_g{i:02}{t}"), f(&v["x"]), f(&v["y"]), v["leaf"].as_str(), &vis, f(&v["cap"]),
                      v["align"].as_str().unwrap_or("left"), v["style"].as_str().unwrap_or("OSD_24_bold"), rgb3(col), None, "")?;
            tp_shared.push([combo.clone(), sw.to_owned(), t.clone()]);
        }
    }
    for (i, (st, v)) in singles.iter().enumerate() {
        let sw = v["switch"].as_str().unwrap();
        for (t, col) in v["colours"].as_object().unwrap() {
            let vis = format!("{H}tp{st}_{sw}_{t}");
            b.tp_text(&format!("rd_tp{st}_w{i:02}{t}"), f(&v["x"]), f(&v["y"]), v["leaf"].as_str(), &vis, f(&v["cap"]),
                      v["align"].as_str().unwrap_or("left"), v["style"].as_str().unwrap_or("OSD_24_bold"), rgb3(col), None, "")?;
        }
    }
    // the labels: live text (white page names, dark STRAIGHT), the rest drawn into pictures
    type LKey = (String, i64, f64, f64, String, Option<[u8; 3]>);
    let mut labs: Vec<(LKey, String)> = Vec::new();
    for (st, p) in &pages {
        for lb in p.get("labels").and_then(Value::as_array).into_iter().flatten() {
            let c = &lb["colour"];
            let col = if c.as_str() == Some("ink") { Some(tp_ink) } else { rgb3(c) };
            let k: LKey = (lb["text"].as_str().unwrap_or("").to_owned(), pyround(f(&lb["x"])) as i64, f(&lb["y"]), f(&lb["cap"]),
                           lb.get("align").and_then(Value::as_str).unwrap_or("left").to_owned(), col);
            match labs.iter_mut().find(|(kk, _)| *kk == k) {
                Some(e) => e.1.push_str(st),
                None => labs.push((k, st.clone())),
            }
        }
    }
    let mut pic_labs: Vec<(LKey, String)> = Vec::new();
    if spec.get("labels_as_pictures").and_then(Value::as_bool).unwrap_or(false) {
        let (pics, live): (Vec<_>, Vec<_>) = labs.into_iter().partition(|(k, _)| k.5.is_some() && k.5 != Some(tp_ink));
        pic_labs = pics;
        labs = live;
    }
    let mut lorder: Vec<usize> = (0..labs.len()).collect();
    lorder.sort_by(|a, c| (labs[*a].0.2, labs[*a].0.1).partial_cmp(&(labs[*c].0.2, labs[*c].0.1)).unwrap());
    for (i, ix) in lorder.iter().enumerate() {
        let ((t, x, y, cap, align, col), sts) = labs[*ix].clone();
        let vis = b.tp_vis(&sts);
        b.tp_text(&format!("rd_tp_l{i:02}"), x as f64, y, None, &vis, cap, &align, "OSD_24_bold", col, None, &t)?;
    }
    if !pic_labs.is_empty() {
        // a picture per (colour, page set)
        let mut groups: Vec<((Option<[u8; 3]>, String), Vec<LKey>)> = Vec::new();
        for (k, sts) in &pic_labs {
            let s: String = TP_ST.chars().filter(|c| sts.contains(*c)).collect();
            let gk = (k.5, s);
            match groups.iter_mut().find(|(g, _)| *g == gk) {
                Some(e) => e.1.push(k.clone()),
                None => groups.push((gk, vec![k.clone()])),
            }
        }
        groups.sort_by(|a, c| (&a.0.1, a.0.0).cmp(&(&c.0.1, c.0.0)));
        for (gi, ((col, sts), ks)) in groups.iter().enumerate() {
            let mut im = Gray::new(1672, 944, 0);
            for (t, x, y, cap, align, _) in ks {
                let px = m_(text.label_px(*cap)); // 2.3.10: the game's font when the helper found it
                let size = 6.max(pyround(px) as i64) as u32;
                text.draw(&mut im, m_(*x as f64), m_(*y), t, size, if align == "centre" { "ms" } else { "ls" })?;
            }
            let v = b.overlay_texture(&format!("rd_ovl_lb{gi:02}"), &im)?;
            let vis = b.tp_vis(sts);
            b.car_quad(&format!("rd_tp_lp{gi:02}"), &v, [0.0, 0.0, 1670.0, 942.0], col.unwrap(), Some(&vis), L_SHAPE + 4)?;
        }
    }
    // the static boxes: one for the pages that have it in one place, sorted as Python sorts the keys
    let mut boxes: Vec<(([f64; 4], [u8; 3], i64), String)> = Vec::new();
    for (st, p) in &pages {
        for bx in p["boxes"].as_array().into_iter().flatten() {
            let role = bx["role"].as_str().unwrap_or("");
            if role == "static" || role == "band" {
                let k = (rect4(&bx["rect"]), rgb3(&bx["colour"]).unwrap(), bx.get("layer").and_then(Value::as_i64).unwrap_or((L_BACK + 2) as i64));
                match boxes.iter_mut().find(|(kk, _)| *kk == k) {
                    Some(e) => e.1.push_str(st),
                    None => boxes.push((k, st.clone())),
                }
            }
        }
    }
    boxes.sort_by(|a, c| a.0.partial_cmp(&c.0).unwrap());
    for (i, ((r, c, layer), sts)) in boxes.iter().enumerate() {
        let vis = b.tp_vis(sts);
        b.tp_box(&format!("rd_tp_b{i:02}"), *r, *c, &vis, *layer as i32)?;
    }
    // the switched cells, a page at a time; rounded cells have a texture a spot
    let mut round: Vec<(([f64; 4], f64), String)> = Vec::new();
    let cell_box = |b: &mut B, round: &mut Vec<(([f64; 4], f64), String)>, name: &str, r: [f64; 4], c: [u8; 3], vis: &str, layer: i32, radius: f64| -> Result<(), String> {
        if radius == 0.0 {
            return b.tp_box(name, r, c, vis, layer);
        }
        let key = (r, radius);
        let view = match round.iter().find(|(k, _)| *k == key) {
            Some((_, v)) => v.clone(),
            None => {
                let mut im = Gray::new(1672, 944, 0);
                im.rounded_rect(m_(r[0]), m_(r[1]), m_(r[2]), m_(r[3]), m_(radius), 255);
                let v = b.overlay_texture(&format!("rd_ovl_r{:03}", round.len()), &im)?;
                round.push((key, v.clone()));
                v
            }
        };
        b.car_quad(name, &view, [0.0, 0.0, 1670.0, 942.0], c, Some(vis), layer)
    };
    for (st, p) in &pages {
        let mut pal: Vec<(&str, [u8; 3])> = vec![("g", [36, 120, 58]), ("p", [100, 60, 160]), ("y", [150, 122, 32])];
        let bxs = p["boxes"].as_array().cloned().unwrap_or_default();
        for r in &bxs {
            let c = rgb3(&r["colour"]).unwrap_or([0, 0, 0]);
            let role = r["role"].as_str().unwrap_or("");
            if role.starts_with("sector") || role == "lastsec" {
                let set = |pal: &mut Vec<(&str, [u8; 3])>, t: &str| pal.iter_mut().find(|e| e.0 == t).unwrap().1 = c;
                if c[1] > c[0] && c[1] > c[2] {
                    set(&mut pal, "g");
                } else if c[2] > c[1] && c[0] > c[1] {
                    set(&mut pal, "p");
                } else if c[0] > c[2] && c[1] > c[2] {
                    set(&mut pal, "y");
                }
            }
        }
        if let Some(sc) = spec.get("sector_colours").and_then(Value::as_object) {
            for (t, c) in sc {
                match pal.iter_mut().find(|e| e.0 == t.as_str()) {
                    Some(e) => e.1 = rgb3(c).unwrap(),
                    None => return Err(format!("sector colour {t} unknown")),
                }
            }
        }
        for (j, r) in bxs.iter().enumerate() {
            let role = r["role"].as_str().unwrap_or("");
            let rect = rect4(&r["rect"]);
            let c = rgb3(&r["colour"]).unwrap_or([0, 0, 0]);
            let layer = r.get("layer").and_then(Value::as_i64).map(|v| v as i32).unwrap_or(L_BACK + 3);
            let radius = r.get("round").map(f).unwrap_or(0.0);
            if role.starts_with("sector") || role == "lastsec" {
                let n = if role == "lastsec" { "ls".to_owned() } else { format!("s{}", &role[role.len() - 1..]) };
                for (t, colour) in pal.clone() {
                    b.tp_box(&format!("rd_tp{st}_{n}{t}"), rect, colour, &format!("{H}tp{st}_{n}_{t}"), L_BACK + 3)?;
                }
            } else if role == "fuel" || role == "delta" {
                let tg = if role == "fuel" { "fu" } else { "dl" };
                let bright = *c.iter().max().unwrap() > 180;
                for (t, colour) in [("g", c), ("r", if bright { [235, 50, 45] } else { [150, 44, 40] }), ("n", if bright { [255, 255, 255] } else { [58, 60, 66] })] {
                    b.tp_box(&format!("rd_tp{st}_{tg}{t}"), rect, colour, &format!("{H}tp{st}_{tg}_{t}"), L_BACK + 3)?;
                }
            } else if role == "mode" {
                let act = r.get("active").and_then(rgb3).unwrap_or([150, 60, 225]);
                for (t, colour) in [("p", act), ("n", c)] {
                    b.tp_box(&format!("rd_tp{st}_md{t}{j}"), rect, colour, &format!("{H}tp{st}_md_{t}"), L_BACK + 3)?;
                }
            } else if role == "ot" {
                let cols = [("n", r.get("off").and_then(rgb3).unwrap_or(c)), ("a", r.get("avail").and_then(rgb3).unwrap_or([22, 63, 143])),
                            ("o", r.get("on").and_then(rgb3).unwrap_or([40, 123, 255]))];
                for (t, colour) in cols {
                    cell_box(&mut b, &mut round, &format!("rd_tp{st}_ot{t}{j}"), rect, colour, &format!("{H}tp{st}_ot_{t}"), layer, radius)?;
                }
            } else if role == "pedal" { // 2.3.11: the throttle / brake light
                let cols = [("n", r.get("off").and_then(rgb3).unwrap_or([30, 30, 34])), ("t", c), ("b", r.get("brake").and_then(rgb3).unwrap_or([225, 40, 40]))];
                for (t, colour) in cols {
                    cell_box(&mut b, &mut round, &format!("rd_tp{st}_pd{t}{j}"), rect, colour, &format!("{H}tp{st}_pd_{t}"), layer, radius)?;
                }
            } else if role == "wband" {
                let sw = r["switch"].as_str().unwrap();
                for (t, colour) in [("g", r.get("green").and_then(rgb3).unwrap_or([82, 184, 73])), ("a", [245, 175, 30]), ("r", [225, 40, 40])] {
                    cell_box(&mut b, &mut round, &format!("rd_tp{st}_{sw}{t}"), rect, colour, &format!("{H}tp{st}_{sw}_{t}"), layer, radius)?;
                }
            } else if role == "tband" {
                let sw = r["switch"].as_str().unwrap();
                for (t, colour) in [("b", [60, 140, 255]), ("g", [67, 202, 0]), ("l", [160, 225, 40]), ("y", [245, 220, 40]),
                                    ("a", [250, 175, 30]), ("o", [245, 115, 30]), ("r", [225, 40, 40])] {
                    cell_box(&mut b, &mut round, &format!("rd_tp{st}_{sw}{t}"), rect, colour, &format!("{H}tp{st}_{sw}_{t}"), layer, radius)?;
                }
            } else if role == "tyre" {
                for (t, colour) in [("s", [230, 40, 40]), ("m", c), ("h", [235, 235, 238]), ("i", [60, 190, 60]), ("w", [40, 110, 255]), ("n", [90, 90, 98])] {
                    b.tp_box(&format!("rd_tp{st}_ty{t}{j}"), rect, colour, &format!("{H}tp{st}_ty_{t}"), L_BACK + 3)?;
                }
            }
        }
        let mut a = pic(p["pic"].as_str().ok_or("a page without its picture")?)?.resize(836, 472);
        for v in a.px.iter_mut() {
            if *v < 12 {
                *v = 0;
            }
        }
        let v = b.overlay_texture(&format!("rd_ovl_tp{st}a"), &a)?;
        let vis = b.tp_vis(st);
        b.car_quad(&format!("rd_tp{st}_pic"), &v, [0.0, 0.0, 1670.0, 942.0], [255, 255, 255], Some(&vis), L_SHAPE + 3)?;
        if let Some(ink) = p.get("ink").and_then(Value::as_str) {
            let k = pic(ink)?.resize(836, 472);
            let v = b.overlay_texture(&format!("rd_ovl_tp{st}k"), &k)?;
            let vis = b.tp_vis(st);
            b.car_quad(&format!("rd_tp{st}_ink"), &v, [0.0, 0.0, 1670.0, 942.0], tp_ink, Some(&vis), L_SHAPE + 5)?;
        }
    }
    // the MGU-K deploying / harvesting boxes, one copy for every page
    let mut kb: Vec<(String, [f64; 4], [u8; 3])> = Vec::new();
    for (_, p) in &pages {
        for bx in p["boxes"].as_array().into_iter().flatten() {
            let role = bx["role"].as_str().unwrap_or("");
            if role == "kdep" || role == "khar" {
                let k = (role.to_owned(), rect4(&bx["rect"]), rgb3(&bx["colour"]).unwrap());
                if !kb.contains(&k) {
                    kb.push(k);
                }
            }
        }
    }
    kb.sort_by(|a, c| a.partial_cmp(c).unwrap());
    for (i, (role, r, c)) in kb.iter().enumerate() {
        b.tp_box(&format!("rd_tp_k{i}"), *r, *c, &format!("{H}{}", if role == "kdep" { "k_dep" } else { "k_har" }), L_BACK + 3)?;
    }
    // 2.2.6: the deployment left this lap (role "deploy"), one bar for every page (the first one's spot)
    let dep = pages.iter().flat_map(|(_, p)| p["boxes"].as_array().cloned().unwrap_or_default())
        .find(|bx| bx["role"].as_str() == Some("deploy"));
    if let Some(bx) = dep {
        let r = rect4(&bx["rect"]);
        let c = rgb3(&bx["colour"]).unwrap_or([67, 202, 0]);
        // 2.2.10: on its pages only when it isn't on all of them (a Dash Editor layout's)
        let dsts: String = pages.iter()
            .filter(|(_, p)| p["boxes"].as_array().is_some_and(|l| l.iter().any(|x| x["role"].as_str() == Some("deploy"))))
            .map(|(st, _)| st.as_str()).collect();
        let dvis = if TP_ST.chars().all(|c| dsts.contains(c)) { None } else { Some(b.tp_vis(&dsts)) };
        b.deploy_bar(game, m_(r[0]), m_(r[1]), m_(r[2]), m_(r[3]), c, dvis.as_deref(), L_BACK + 3)?;
    }
    // the screen's own pop-ups
    let own_text = |b: &mut B, name: &str, sp: (f64, f64, f64), leaf: Option<&str>, vis: &str, colour: Option<[u8; 3]>, layer: i32, value: &str| {
        b.tp_text(name, sp.0, sp.1, leaf, vis, sp.2, "centre", "OSD_24_bold", colour, Some(layer), value)
    };
    let spec_of = |sp0: &Value, k: Option<&str>| -> (f64, f64, f64) {
        match k {
            None => (f(&sp0["x"]), f(&sp0["y"]), f(&sp0["cap"])),
            Some(k) => (f(&sp0["x"]), sp0.get(format!("y{k}")).map(f).unwrap_or(f(&sp0["y"])), sp0.get(format!("cap{k}")).map(f).unwrap_or(f(&sp0["cap"]))),
        }
    };
    {
        let pr = rect4(&spec["popup"]);
        let pt = &spec["popup_text"];
        // 2.1.2: popup_back (the area a part-screen pop-up blanks, under its box), as tools/build_ui.py
        let pb = spec.get("popup_back").filter(|v| !v.is_null());
        for (tag, c) in spec.get("popup_colours").and_then(Value::as_object).into_iter().flatten() {
            if let Some(pb) = pb {
                b.tp_box(&format!("rd_pop_bk_{tag}"), rect4(&pb["rect"]), rgb3(&pb["colour"]).unwrap_or([0, 0, 0]),
                         &format!("{H}pop_{tag}"), L_POP - 1)?;
            }
            b.tp_box(&format!("rd_pop_{tag}"), pr, rgb3(c).unwrap(), &format!("{H}pop_{tag}"), L_POP)?;
        }
        let tones: Vec<String> = spec.get("popup_tones").and_then(Value::as_array).map(|a| a.iter().filter_map(|x| x.as_str().map(str::to_owned)).collect())
            .unwrap_or_else(|| vec!["light".into(), "dark".into()]);
        for (tone, colour) in [("light", None), ("dark", Some(tp_ink))] {
            if !tones.iter().any(|t| t == tone) {
                continue;
            }
            for (part, leaf, t) in [("title", "pop_title", "t"), ("value", "pop_value", "v")] {
                let sp0 = &pt[part];
                let sizes: Vec<(&str, Option<&str>)> = if sp0.get("cap_small").is_some() { vec![("b", Some("")), ("s", Some("_small"))] } else { vec![("", None)] };
                for (sz, k) in sizes {
                    let vis = if k.is_some() { format!("{H}pop_{tone}_{t}{sz}") } else { format!("{H}pop_{tone}") };
                    // 2.1.2: a part's own colour ("ink" or [r, g, b]), as tools/build_ui.py
                    let pc = match sp0.get("colour") {
                        Some(Value::String(s)) if s == "ink" => Some(tp_ink),
                        Some(c) => rgb3(c).or(colour),
                        None => colour,
                    };
                    own_text(&mut b, &format!("rd_pop_{part}_{tone}{sz}"), spec_of(sp0, k), Some(leaf), &vis, pc, L_POPTEXT, "")?;
                }
            }
        }
    }
    {
        let ar = rect4(&spec["alert"]);
        let at = &spec["alert_text"];
        for (tag, c) in spec.get("alert_colours").and_then(Value::as_object).into_iter().flatten() {
            b.tp_box(&format!("rd_row_{tag}"), ar, rgb3(c).unwrap(), &format!("{H}row_{tag}"), L_POPTEXT + 1)?;
        }
        b.tp_box("rd_fl_bar", ar, [150, 60, 225], &format!("{H}fl_bar"), L_POPTEXT + 1)?;
        for (tone, colour) in [("light", None), ("dark", Some(tp_ink))] {
            for ln in ["l1", "l2"] {
                let sp0 = &at[ln];
                let sizes: Vec<(&str, Option<&str>)> = if sp0.get("cap_small").is_some() { vec![("b", Some("")), ("s", Some("_small"))] } else { vec![("", None)] };
                for (sz, k) in sizes {
                    let vis = if k.is_some() { format!("{H}row_{tone}_{sz}") } else { format!("{H}row_{tone}") };
                    own_text(&mut b, &format!("rd_row_{ln}_{tone}{sz}"), spec_of(sp0, k), Some(&format!("row_{ln}")), &vis, colour, L_POPTEXT + 2, "")?;
                }
            }
        }
        let w = (ar[2] - ar[0]) - 60.0;
        let cap = 60f64.min(w / (12.0 * 1.15 * 1.045));
        for (n, ln) in [("fl_l1", "l1"), ("fl_l2", "l2")] {
            let sp = &at[ln];
            let y = sp.get("y_small").map(f).unwrap_or(f(&sp["y"]));
            own_text(&mut b, &format!("rd_{n}"), (f(&sp["x"]), y, cap), Some(n), &format!("{H}fl_bar"), None, L_POPTEXT + 2, "")?;
        }
    }
    if let Some(ms) = spec.get("mode_switch").filter(|v| !v.is_null()) {
        b.tp_box("rd_mode_l", rect4(&ms["left"]), rgb3(&ms["left_colour"]).unwrap(), &format!("{H}full_mode"), L_FULL + 4)?;
        for (t, c) in [("y", rgb3(&ms["right_colour"]).unwrap()), ("r", ms.get("red").and_then(rgb3).unwrap_or([215, 0, 0])),
                       ("g", ms.get("green").and_then(rgb3).unwrap_or([67, 202, 0]))] {
            b.tp_box(&format!("rd_mode_r{t}"), rect4(&ms["right"]), c, &format!("{H}full_mode_{t}"), L_FULL + 4)?;
        }
        let lab = &ms["label"];
        own_text(&mut b, "rd_mode_label", (f(&lab["x"]), f(&lab["y"]), f(&lab["cap"])), None, &format!("{H}full_mode"), None, L_FULL + 5, lab["text"].as_str().unwrap_or(""))?;
        let mv = &ms["value"];
        let big = (f(&mv["x"]), f(&mv["y"]), f(&mv["cap"]));
        let small = (f(&mv["x"]), mv.get("y_small").map(f).unwrap_or(f(&mv["y"])), mv.get("cap_small").map(f).unwrap_or(f(&mv["cap"])));
        own_text(&mut b, "rd_mode_value_l", big, Some("full_mode_val"), &format!("{H}full_mode_light"), None, L_FULL + 5, "")?;
        if mv.get("cap_small").is_some() {
            own_text(&mut b, "rd_mode_value_db", big, Some("full_mode_val"), &format!("{H}full_mode_dark_b"), Some(tp_ink), L_FULL + 5, "")?;
            own_text(&mut b, "rd_mode_value_ds", small, Some("full_mode_val"), &format!("{H}full_mode_dark_s"), Some(tp_ink), L_FULL + 5, "")?;
        } else {
            own_text(&mut b, "rd_mode_value_d", big, Some("full_mode_val"), &format!("{H}full_mode_dark"), Some(tp_ink), L_FULL + 5, "")?;
        }
    }
    // the bars: the battery (blue / its own colour in overtake) and the fuel gauge, a copy a page
    for (st, p) in &pages {
        for bar in p["bars"].as_array().into_iter().flatten() {
            let segs = bar["segs"].as_array().cloned().unwrap_or_default();
            let n = segs.len();
            let fuel = bar.get("kind").and_then(Value::as_str) == Some("fuel");
            let lit = rgb3(&bar["lit"]).unwrap();
            let ot = bar.get("ot").and_then(rgb3).unwrap_or([40, 110, 255]);
            for (i, r) in segs.iter().enumerate() {
                let pp = i * 100 / n;
                let r = rect4(r);
                if fuel {
                    b.tp_box(&format!("rd_tp{st}_f{pp:02}"), r, lit, &format!("{H}tp{st}_f{pp:02}"), L_BACK + 4)?;
                    continue;
                }
                b.tp_box(&format!("rd_tp{st}_b{pp:02}"), r, lit, &format!("{H}tp{st}_b{pp:02}"), L_BACK + 4)?;
                b.tp_box(&format!("rd_tp{st}_o{pp:02}"), r, ot, &format!("{H}tp{st}_o{pp:02}"), L_BACK + 4)?;
            }
        }
    }
    // Spool Up's screens
    let spv = "#view_model_data.hud_spool_";
    let wt = b.white_texture();
    b.car_quad("rd_spool_blue", &wt, [0.0, 0.0, 1670.0, 942.0], [25, 80, 215], Some(&format!("{spv}gauge")), L_FULL + 8)?;
    b.car_quad("rd_spool_green", &wt, [0.0, 0.0, 1670.0, 942.0], [30, 150, 65], Some(&format!("{spv}full")), L_FULL + 10)?;
    // 2.1.8: the words above the start lights (assets/spool_*.png at y 190; build_ui SPOOL_WORD_Y)
    for (tag, png, vis, layer) in [("c", SPOOL_C_PNG, "gauge", L_FULL + 9), ("f", SPOOL_F_PNG, "full", L_FULL + 11)] {
        let (im, _) = img::decode_png_gray(png)?;
        let v = b.overlay_texture(&format!("rd_ovl_sp{tag}0"), &im)?;
        b.car_quad(&format!("rd_spool_{tag}"), &v, [0.0, 0.0, 1670.0, 942.0], [250, 250, 252], Some(&format!("{spv}{vis}")), layer)?;
    }

    // ---- the steps before writing
    let uidf: Vec<(String, Vec<u8>)> = game.archives.iter().flat_map(|(_, r)| r.iter().filter(|x| x.1 == "UIDF").map(|x| (x.0.clone(), x.2.clone()))).collect();
    let keep = layout::shared_stock_elements(&b.lcd, &uidf, TPL)?;
    let (g, h, dr) = layout::strip_stock(&mut b.lcd, &mut b.tpl, &keep);
    report.push(format!("the game's wheel screen: {g} elements ({h} nodes) out, {dr} widget node path(s) with them"));
    let (w0, w1) = layout::order_widgets(&mut b.tpl);
    report.push(format!("colour widgets: up to widget {w0} / {w1}"));
    let cap = spec.get("colour_limit").and_then(Value::as_i64).unwrap_or(70); // 2.3.12: 64 -> 70 (the Red Bull screen runs 70)
    if w1 > 98 || w1 >= cap {
        return Err(format!("{} coloured widgets: past the screen limit {cap}", w1 + 1));
    }
    let (n0, n1) = layout::order_nodes(&mut b.lcd, &b.tpl);
    report.push(format!("colour nodes: up to node {n0} / {n1}"));
    if n1 > 104 {
        return Err("the coloured nodes reach past node 104, the tested limit".into());
    }
    let top = b.lcd.children_mut().items.len();
    if top % 256 > TOP_MOD_MAX {
        let pad = 256 - top % 256 + TOP_PAD_TO;
        for i in 0..pad {
            b.lcd.add_null(&format!("rd_pad{i:03}"), &mut b.rng)?;
        }
        report.push(format!("top-level nodes: {top} ({} past 256s) + {pad} empty", top % 256));
    }
    let lcd = b.lcd.encode();
    let tpl = b.tpl.encode();
    let problems = layout::archive_check(&lcd, &tpl, &game.archives, LCD, TPL);
    if !problems.is_empty() {
        return Err(format!("the launcher would refuse this layout: {}", problems.join("; ")));
    }
    // text scale and width within what has loaded
    for n in b.lcd.nodes() {
        let name = n.as_dict().and_then(|d| d.get("name")).and_then(Node::as_str).unwrap_or("");
        let sc = match n.as_dict().and_then(|d| d.get("scale")) { Some(Node::Vec3(v)) => v[0] as f64, _ => 1.0 };
        let bw = match get_param(n, "boxWidth") { Some(Node::F32(v)) => *v as f64, _ => 0.0 };
        if get_param(n, "style").is_some() && name.starts_with("rd_") && (sc > TEXT_SCALE_MAX + 0.01 || bw * sc > 4.6 * TEXT_SCALE_MAX + 0.01) {
            return Err(format!("text {name}: scale {sc:.2}, {:.2} wide scaled: past what loaded", bw * sc));
        }
        if bw > 4.61 {
            return Err(format!("text {name} is {bw:.2} wide: past 4.6 the game aborted"));
        }
    }
    let n_nodes = match b.lcd.scene0().as_dict().and_then(|d| d.get("nodeidlookup")) { Some(Node::List(l)) => l.items.len(), _ => 0 };
    report.push(format!("lcd nodes: {n_nodes} of 2450"));
    if n_nodes > 2450 {
        return Err(format!("the layout has {n_nodes} nodes: past 2450"));
    }
    report.push(format!("materials: {} an archive of 300", b.materials.len()));
    if b.materials.len() > 300 {
        return Err(format!("{} materials an archive: past 300", b.materials.len()));
    }
    // the ops
    let mut ops = Vec::new();
    for p in PKGS {
        ops.push(json!({"op": "replace-resource", "erp": p, "resource": LCD, "source": format!("{outp}/lcd_display.idf")}));
        ops.push(json!({"op": "replace-resource", "erp": p, "resource": TPL, "source": format!("{outp}/race_assets_f1.ui")}));
        if b.dep_built {
            ops.push(json!({"op": "replace-resource", "erp": p, "resource": ANST_RES, "source": format!("{outp}/lcd_anim_strings.anst")}));
            ops.push(json!({"op": "add-resource", "erp": p, "resource": DEP_RES, "type": "AnimClip",
                "sources": [format!("{outp}/clips/rd_dep_anim.temp"), format!("{outp}/clips/rd_dep_anim.syst")]}));
        }
        ops.push(json!({"op": "copy-resource", "erp": p, "from_erp": LOGO_FROM, "resource": LOGO_SOURCE, "as": LOGO_IMAGE}));
        for (res, rtype, sources) in b.textures.iter().chain(&b.materials).chain(&b.bindings).chain(&b.boot_extra) {
            ops.push(json!({"op": "add-resource", "erp": p, "resource": res, "type": rtype, "sources": sources}));
        }
    }
    Ok(Built { lcd, tpl, files: b.files, ops, tp_shared, report })
}
