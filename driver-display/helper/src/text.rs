//! Text drawn into the build's pictures (the label pictures, NO OVERTAKING), as PIL's ImageDraw.text does with
//! Bahnschrift Bold: the glyphs of the string combined into one coverage layer (the brighter of overlapping glyphs, as
//! PIL's font rendering), laid over the picture in white. Anchors: 'ls' (left, baseline), 'ms' (middle, baseline).
//!
//! Oracle mode (the self-test): the layers PIL drew in a Python build, in draw order, used instead, so the rest of the
//! build can be checked byte for byte; the font's own rendering is compared with them separately.

use crate::img::{self, Gray};
use ab_glyph::{Font, FontVec, ScaleFont, VariableFont, point};

pub enum TextDraw {
    Font(FontVec),
    /// 2.3.10: the game's own wheel font (gamefont.rs) and its cap height in ems
    Game(FontVec, f64),
    Oracle { dir: std::path::PathBuf, next: usize },
}

impl TextDraw {
    /// Bahnschrift Bold from the Windows fonts folder. 2.3.8, Linux: Bahnschrift if the user installed it in a fonts
    /// folder, else Titillium Web Bold from the addon's bin/ (OFL, shipped for the Dash Editor): Microsoft's licence
    /// doesn't let the addon ship Bahnschrift, so labels look a little different there.
    pub fn bahnschrift() -> Result<TextDraw, String> {
        let path = Self::font_path().ok_or("no label font: bahnschrift.ttf (Windows fonts) or bin/TitilliumWeb-Bold.ttf")?;
        let data = std::fs::read(&path).map_err(|e| format!("{}: {e}", path.display()))?;
        let mut f = FontVec::try_from_vec(data).map_err(|e| e.to_string())?;
        f.set_variation(b"wght", 700.0); // Bahnschrift is a variable font; Titillium Bold isn't (no change)
        Ok(TextDraw::Font(f))
    }

    fn font_path() -> Option<std::path::PathBuf> {
        use std::path::PathBuf;
        let mut dirs: Vec<PathBuf> = Vec::new();
        if cfg!(windows) {
            dirs.push(PathBuf::from(std::env::var("WINDIR").unwrap_or_else(|_| "C:\\Windows".into())).join("Fonts"));
        } else {
            if let Some(h) = std::env::var_os("HOME").map(PathBuf::from) {
                dirs.push(h.join(".local/share/fonts"));
                dirs.push(h.join(".fonts"));
            }
            dirs.push(PathBuf::from("/usr/local/share/fonts"));
            dirs.push(PathBuf::from("/usr/share/fonts"));
        }
        // the font itself or one or two folders down (Linux font folders are sorted by foundry / family)
        for d in &dirs {
            let mut level = vec![d.clone()];
            for _ in 0..3 {
                let mut next = Vec::new();
                for dir in &level {
                    let Ok(rd) = std::fs::read_dir(dir) else { continue };
                    for e in rd.flatten() {
                        let p = e.path();
                        if p.is_dir() {
                            next.push(p);
                        } else if p.file_name().and_then(|n| n.to_str()).is_some_and(|n| n.eq_ignore_ascii_case("bahnschrift.ttf")) {
                            return Some(p);
                        }
                    }
                }
                level = next;
            }
        }
        // the addon's own: bin/ beside this program
        let own = std::env::current_exe().ok()?.parent()?.join("TitilliumWeb-Bold.ttf");
        own.exists().then_some(own)
    }

    /// 2.3.10: the game's wheel font, taken from the player's install (gamefont::cached).
    pub fn game(path: &std::path::Path) -> Result<TextDraw, String> {
        let data = std::fs::read(path).map_err(|e| format!("{}: {e}", path.display()))?;
        let f = FontVec::try_from_vec(data).map_err(|e| e.to_string())?;
        let cap = crate::gamefont::metrics(&f).ok_or("the game font has no H")?.cap_em;
        Ok(TextDraw::Game(f, cap))
    }

    /// The pixels-per-em size that gives a label picture the cap height a live text of `cap` (the spec's) is drawn
    /// at: 1.1 x cap. Bahnschrift's cap height is taken as 0.7 em, as tools/build_ui.py does (byte parity).
    pub fn label_px(&self, cap: f64) -> f64 {
        match self {
            TextDraw::Game(_, cap_em) => cap * 1.1 / cap_em,
            _ => cap * 1.1 / 0.7,
        }
    }

    pub fn oracle(dir: &std::path::Path) -> TextDraw {
        TextDraw::Oracle { dir: dir.to_path_buf(), next: 0 }
    }

    /// The text's coverage layer for a picture of w x h.
    pub fn layer(&mut self, w: usize, h: usize, x: f64, y: f64, text: &str, size: u32, anchor: &str) -> Result<Gray, String> {
        match self {
            TextDraw::Oracle { dir, next } => {
                let p = dir.join(format!("text_{:03}.png", *next));
                *next += 1;
                let (g, _) = img::decode_png_gray(&std::fs::read(&p).map_err(|e| format!("{}: {e}", p.display()))?)?;
                if (g.w, g.h) != (w, h) {
                    return Err(format!("{} is {}x{}, not {w}x{h}", p.display(), g.w, g.h));
                }
                Ok(g)
            }
            TextDraw::Font(font) | TextDraw::Game(font, _) => {
                // PIL's size is pixels per em; ab_glyph's scale is the ascent-to-descent height in pixels
                let upem = font.units_per_em().ok_or("the font has no units per em")?;
                let scale = ab_glyph::PxScale::from(size as f32 * font.height_unscaled() / upem);
                let sf = font.as_scaled(scale);
                let ids: Vec<_> = text.chars().map(|c| font.glyph_id(c)).collect();
                let mut adv = Vec::with_capacity(ids.len());
                let mut caret = 0.0f32;
                // advances in whole pixels, as FreeType's hinting (PIL's default) rounds them
                for (i, g) in ids.iter().enumerate() {
                    if i > 0 {
                        caret += sf.kern(ids[i - 1], *g).round();
                    }
                    adv.push(caret);
                    caret += sf.h_advance(*g).round();
                }
                let x0 = if anchor.starts_with('m') { x as f32 - caret / 2.0 } else { x as f32 };
                // the vertical anchor: 's' the baseline, 'm' halfway between the ascender and the descender
                let y = if anchor.ends_with('m') { y as f32 + (sf.ascent() + sf.descent()) / 2.0 } else { y as f32 } as f64;
                let mut layer = Gray::new(w, h, 0);
                for (g, a) in ids.iter().zip(&adv) {
                    let glyph = g.with_scale_and_position(scale, point(x0 + a, y as f32));
                    if let Some(og) = font.outline_glyph(glyph) {
                        let b = og.px_bounds();
                        og.draw(|gx, gy, c| {
                            let (px, py) = (b.min.x as i64 + gx as i64, b.min.y as i64 + gy as i64);
                            if px >= 0 && py >= 0 && (px as usize) < w && (py as usize) < h {
                                let v = (c * 255.0).round().clamp(0.0, 255.0) as u8;
                                let o = &mut layer.px[py as usize * w + px as usize];
                                *o = (*o).max(v);
                            }
                        });
                    }
                }
                Ok(layer)
            }
        }
    }

    /// The text drawn in white into the picture.
    pub fn draw(&mut self, pic: &mut Gray, x: f64, y: f64, text: &str, size: u32, anchor: &str) -> Result<(), String> {
        let l = self.layer(pic.w, pic.h, x, y, text, size, anchor)?;
        pic.blend_white(&l);
        Ok(())
    }
}
