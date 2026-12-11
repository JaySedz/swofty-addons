//! 2.3.10: the wheel screen's own font, read from the player's game install. The game keeps it as a UIFont
//! (`ui_package/art/fonts/formula1-tv-600_bold_web.font` in fonts_efigs_r_p.erp): a glyph atlas plus an `fmta`
//! fragment, and that fragment holds the original TrueType file (Formula1-TV-600 Bold). It is the font's owners'
//! (all rights reserved): Driver Display never ships it. Each player's helper takes it from their own game files into
//! the launcher's cache folder, and uses it only there: for the label pictures of a Dash Editor screen and for the
//! Dash Editor's preview, so both show the game's own letters at the game's own widths.

use ab_glyph::{Font, FontVec};
use std::collections::HashMap;
use std::path::{Path, PathBuf};

/// The archive with the wheel's font, game-relative.
pub const ERP_REL: &str = "2025_asset_groups/ui_package/fonts_efigs_r_p.erp";
const RES: &str = "formula1-tv-600_bold_web.font";

/// The TrueType file inside the font resource's `fmta` fragment.
pub fn extract(erp_bytes: &[u8]) -> Result<Vec<u8>, String> {
    let ents = crate::erp::entries(erp_bytes)?;
    let e = ents.iter().find(|e| e.name.ends_with(RES) && e.rtype == "UIFont").ok_or("no wheel font in the archive")?;
    let fr = e.frags.iter().find(|f| f.name == "fmta").ok_or("the wheel font has no fmta fragment")?;
    let d = crate::erp::fragment(erp_bytes, fr)?;
    find_sfnt(&d).ok_or_else(|| "no TrueType font inside the game's wheel font".into())
}

/// The first whole TrueType file (version 1.0 header, a table directory whose tables all lie inside) in d.
fn find_sfnt(d: &[u8]) -> Option<Vec<u8>> {
    let be32 = |o: usize| u32::from_be_bytes([d[o], d[o + 1], d[o + 2], d[o + 3]]) as usize;
    let mut i = 0;
    while i + 12 <= d.len() {
        if d[i..i + 4] == [0, 1, 0, 0] {
            let n = u16::from_be_bytes([d[i + 4], d[i + 5]]) as usize;
            if (4..=40).contains(&n) && i + 12 + 16 * n <= d.len() {
                let mut end = 0;
                let mut ok = true;
                for t in 0..n {
                    let r = i + 12 + 16 * t;
                    if !d[r..r + 4].iter().all(|c| c.is_ascii_graphic() || *c == b' ') {
                        ok = false;
                        break;
                    }
                    end = end.max(be32(r + 8) + be32(r + 12));
                }
                if ok && end > 12 + 16 * n && i + end <= d.len() {
                    let ttf = d[i..i + end].to_vec();
                    if FontVec::try_from_vec(ttf.clone()).is_ok() {
                        return Some(ttf);
                    }
                }
            }
        }
        i += 1;
    }
    None
}

/// The font file in `cache`/gamefont, taken from `erp` again when that changed (its size or time stamp).
pub fn cached(erp: &Path, cache: &Path) -> Result<PathBuf, String> {
    let meta = std::fs::metadata(erp).map_err(|e| format!("{}: {e}", erp.display()))?;
    let stamp = format!("{} {:?}", meta.len(), meta.modified().ok());
    let dir = cache.join("gamefont");
    let ttf = dir.join("wheel.ttf");
    let st = dir.join("stamp.txt");
    if ttf.exists() && std::fs::read_to_string(&st).ok().as_deref() == Some(stamp.as_str()) {
        return Ok(ttf);
    }
    let data = std::fs::read(erp).map_err(|e| format!("{}: {e}", erp.display()))?;
    let font = extract(&data)?;
    std::fs::create_dir_all(&dir).map_err(|e| e.to_string())?;
    std::fs::write(&ttf, &font).map_err(|e| e.to_string())?;
    std::fs::write(&st, stamp).ok();
    Ok(ttf)
}

/// The font's cap height in ems (from its H) and each printable character's advance in cap heights: the same
/// measure as the editor's width table, so the build fits text exactly as the game draws it.
pub struct Metrics {
    pub cap_em: f64,
    pub widths: HashMap<char, f64>,
}

pub fn metrics(font: &FontVec) -> Option<Metrics> {
    let upem = font.units_per_em()? as f64;
    let h = font.outline(font.glyph_id('H'))?;
    let cap = (h.bounds.max.y - h.bounds.min.y).abs() as f64; // ab_glyph's outline bounds run top-down
    if cap <= 0.0 {
        return None;
    }
    let mut widths = HashMap::new();
    for c in (0x20u8..0x7f).map(char::from).chain(['°', '€', '£']) {
        let id = font.glyph_id(c);
        if id.0 != 0 || c == ' ' {
            widths.insert(c, font.h_advance_unscaled(id) as f64 / cap);
        }
    }
    Some(Metrics { cap_em: cap / upem, widths })
}
