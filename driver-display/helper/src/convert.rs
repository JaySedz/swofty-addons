//! A Dash Editor layout (dd-layout-1, the editor's Export layout) turned into a Driver Display screen (the screen.json
//! format 2 spec and its seven page pictures), ported from tools/layout_to_screen.py. See that file for how each
//! editor element becomes part of the screen; this follows it line for line, Python's rounding included.

use crate::img::{self, Gray};
use serde_json::{Map, Value, json};

const PAGES: &str = "rqsdept";
const SC_PAGES: &str = "set";
const GAME_H: f64 = 1.1;
const INK: [u8; 3] = [10, 10, 12];

/// Each character's width in cap heights (the F1 Display Bold measurements the editor uses).
fn f1w(c: char) -> Option<f64> {
    Some(match c {
        ' ' => 0.32, '!' => 0.448, '"' => 0.72, '#' => 1.111, '$' => 1.003, '%' => 1.128, '&' => 1.085, '\'' => 0.413,
        '(' => 0.596, ')' => 0.596, '*' => 0.697, '+' => 0.781, ',' => 0.379, '-' => 0.488, '.' => 0.44, '/' => 0.52,
        '0' => 1.125, '1' => 0.843, '2' => 0.923, '3' => 0.953, '4' => 1.089, '5' => 0.945, '6' => 1.019, '7' => 0.915,
        '8' => 1.001, '9' => 1.019, ':' => 0.44, ';' => 0.396, '<' => 0.628, '=' => 0.701, '>' => 0.628, '?' => 0.835,
        '@' => 1.117, 'A' => 1.187, 'B' => 1.063, 'C' => 0.961, 'D' => 1.133, 'E' => 0.997, 'F' => 0.955, 'G' => 1.14,
        'H' => 1.18, 'I' => 0.453, 'J' => 0.843, 'K' => 1.073, 'L' => 0.901, 'M' => 1.547, 'N' => 1.295, 'O' => 1.165,
        'P' => 1.037, 'Q' => 1.165, 'R' => 1.077, 'S' => 1.003, 'T' => 1.093, 'U' => 1.133, 'V' => 1.08, 'W' => 1.627,
        'X' => 1.124, 'Y' => 1.067, 'Z' => 0.959,
        _ => return None,
    })
}

/// 2.3.10: the game's own font widths (gamefont::metrics), once the helper has read them from the player's install;
/// until then (and in the build tools) the F1 Display measurements above, as tools/layout_to_screen.py has them.
static GAME_W: std::sync::OnceLock<std::collections::HashMap<char, f64>> = std::sync::OnceLock::new();

/// 2.3.10: the game draws live text (OSD_24_bold) about 8 % bigger than this model's 1.1 x the cap asked for
/// (measured against the real font's widths: STRAIGHT in a user's screenshot and an earlier photo). With the real
/// font in use, a converted screen's live text is scaled by this, so it comes out at the size the editor shows.
pub const LIVE_SCALE: f64 = 1.0 / 1.08;

pub fn use_game_widths(w: std::collections::HashMap<char, f64>) {
    GAME_W.set(w).ok();
}

pub fn text_w(s: &str, cap: f64) -> f64 {
    if let Some(g) = GAME_W.get() {
        let w = |c: char| g.get(&c).copied();
        return s.chars().map(|c| w(c).or_else(|| c.to_uppercase().next().and_then(w)).unwrap_or(1.0)).sum::<f64>() * cap;
    }
    s.chars().map(|c| f1w(c).or_else(|| c.to_uppercase().next().and_then(f1w)).unwrap_or(1.0)).sum::<f64>() * cap
}

/// Python's round(x): to the nearest whole number, halves to even.
pub fn pyround(x: f64) -> i64 {
    x.round_ties_even() as i64
}

/// Python's round(x, 1): the exact value rounded to one decimal, halves to even (as Rust's formatting rounds).
pub fn pyround1(x: f64) -> f64 {
    format!("{x:.1}").parse().unwrap()
}

fn leaf_of(k: &str) -> Option<(&'static str, &'static str)> {
    Some(match k {
        "speed" => ("@speed_str", "300"), "speed_unit" => ("@speed_unit", "KPH"), "gear" => ("gear", "8"),
        "sgear" => ("sgear", "8"), "rpm" => ("fp_rev", "12000"), "cur" => ("cur", "1:23.456"),
        "last" => ("fp_last", "1:23.456"), "pb" => ("fp_pb", "1:23.456"), "delta" => ("fp_delta", "-0.213"),
        "pos" => ("pos", "P20"), "lap" => ("fp_lap", "58"), "togo" => ("fp_togo", "58"), "tl" => ("sess_left", "58:00"),
        "st" => ("fp_stint", "30"), "bb" => ("bbal", "58%"), "diff" => ("diff", "100%"), "fu" => ("fuel", "+0.42"),
        "ca" => ("fp_gap0", "+12.204"), "cb" => ("fp_gap1", "+12.204"), "word" => ("fp_word", "QUALIFYING"),
        "rj" => ("rejoin", "P20"), "pwl" => ("fp_pwl", "L22-25"), "tyn" => ("tyre", "MEDIUM"),
        "tyre_age" => ("tyre_age", "30"), "code_a" => ("code_a", "WWW"), "code_b" => ("code_b", "WWW"),
        "pst" => ("pst", "22.45 s"), "wing" => ("fp_wing", "YES"), "scd" => ("fp_scd", "+0.512"),
        "soc" => ("soc_pct", "100%"), "mix" => ("mix", "RICH"), "ersmode" => ("ers_mode", "NONE"),
        _ => return None,
    })
}

/// 2.3.11: a tyre temperature / wear drawn as coloured text: its band's colours (the Red Bull screen's)
fn tyre_text_colours() -> Value {
    json!({"b": [60, 140, 255], "g": [67, 202, 0], "l": [160, 225, 40], "y": [245, 220, 40], "a": [250, 175, 30], "o": [245, 115, 30], "r": [225, 40, 40], "n": null})
}
fn wear_text_colours() -> Value {
    json!({"g": [67, 202, 0], "a": [245, 175, 30], "r": [225, 40, 40], "n": null})
}

fn sign_of(k: &str) -> Option<(&'static str, Value)> {
    match k {
        "delta" => Some(("dl", json!({"g": [67, 202, 0], "r": [225, 40, 40], "n": null}))),
        "fu" => Some(("fu", json!({"g": [90, 215, 40], "r": [235, 55, 45], "n": null}))),
        _ => None,
    }
}

fn rgb(v: Option<&Value>) -> Option<[u8; 3]> {
    let s = v?.as_str()?.trim_start_matches('#');
    if s.len() < 6 {
        return None;
    }
    let p = |i: usize| u8::from_str_radix(&s[i..i + 2], 16).ok();
    Some([p(0)?, p(2)?, p(4)?])
}

fn neutral(c: [u8; 3]) -> bool {
    c.iter().max().unwrap() - c.iter().min().unwrap() < 12
}

fn num(e: &Value, k: &str) -> f64 {
    e.get(k).and_then(Value::as_f64).unwrap_or(0.0)
}

/// A whole number stays an integer in the spec (as Python keeps the layout's ints), else a float.
fn n(x: f64) -> Value {
    if x.fract() == 0.0 && x.abs() < 1e15 { json!(x as i64) } else { json!(x) }
}

fn rgbv(c: [u8; 3]) -> Value {
    json!(c)
}

/// A value placed like the editor previews it: centred in its box's height, shrunk to fit its width.
#[allow(clippy::too_many_arguments)]
fn value(key: &str, leaf: &str, sample: &str, x: f64, y: f64, w: f64, h: f64, align: &str, colour: Value, style: &str) -> Map<String, Value> {
    let mut cap = h;
    let mut tw = text_w(sample, cap);
    if tw > w && w > 0.0 {
        cap *= w / tw;
        tw = w;
    }
    let base = y + h / 2.0 + cap / 2.0;
    let px = match align {
        "left" => x,
        "centre" => x + w / 2.0,
        _ => x + w - tw,
    };
    let mut v = Map::new();
    v.insert("key".into(), json!(key));
    v.insert("leaf".into(), json!(leaf));
    v.insert("x".into(), json!(pyround1(px)));
    v.insert("y".into(), json!(pyround(base)));
    v.insert("align".into(), json!(if align == "centre" { "centre" } else { "left" }));
    v.insert("cap".into(), json!(pyround1(if style == "OSD_80_bold" { cap } else { cap / GAME_H })));
    v.insert("style".into(), json!(style));
    v.insert("dark".into(), json!(false));
    v.insert("colour".into(), colour);
    v
}

fn segments(x: f64, y: f64, w: f64, h: f64, n_: usize, gap: f64, vertical: bool) -> Vec<Value> {
    (0..n_)
        .map(|i| {
            let i_ = i as f64;
            if vertical {
                let sh = (h - gap * (n_ as f64 - 1.0)) / n_ as f64;
                json!([n(x), pyround(y + h - (i_ + 1.0) * sh - i_ * gap), n(x + w), pyround(y + h - i_ * sh - i_ * gap)])
            } else {
                let sw = (w - gap * (n_ as f64 - 1.0)) / n_ as f64;
                json!([pyround(x + i_ * (sw + gap)), n(y), pyround(x + i_ * (sw + gap) + sw), n(y + h)])
            }
        })
        .collect()
}

pub struct Screen {
    pub spec: Value,
    pub pictures: Vec<(String, Gray)>,
    pub notes: Vec<String>,
}

pub fn convert(layout: &Value, sid: &str, label: &str) -> Result<Screen, String> {
    if layout.get("format").and_then(Value::as_str) != Some("dd-layout-1") {
        return Err("not a Dash Editor layout (format dd-layout-1)".into());
    }
    let els = layout["elements"].as_array().ok_or("the layout has no elements")?;
    let mut warn: Vec<String> = Vec::new();
    let mut pages = Map::new();
    let mut pictures = Vec::new();
    let mut alert: Option<[f64; 4]> = None;
    let mut popup: Option<[f64; 4]> = None; // 2.1.3: the editor's setting pop-up area (was always the whole screen)
    let mut car_rect: Option<[f64; 4]> = None;
    for st in PAGES.chars() {
        let sc = SC_PAGES.contains(st);
        let mut pic = Gray::new(1280, 720, 0);
        let (mut boxes, mut values, mut labels, mut bars): (Vec<Value>, Vec<Value>, Vec<Value>, Vec<Value>) =
            (vec![], vec![], vec![], vec![]);
        for e in els {
            let on = match e.get("pages").and_then(Value::as_array) {
                Some(p) => p.iter().any(|x| x.as_str() == Some(&st.to_string())),
                None => true,
            };
            if !on {
                continue;
            }
            let k = e["element"].as_str().unwrap_or("");
            let (x, y, w, h) = (num(e, "x"), num(e, "y"), num(e, "w"), num(e, "h"));
            let rect = json!([n(x), n(y), n(x + w), n(y + h)]);
            let col = rgb(e.get("colour"));
            let radius = num(e, "radius");
            match k {
                "box" | "hline" => {
                    if let Some(c) = col {
                        if neutral(c) {
                            pic.rounded_rect(x, y, x + w, y + h, radius, c[0]);
                        } else {
                            pic.rect(x, y, x + w, y + h, 0);
                            boxes.push(json!({"rect": rect, "colour": rgbv(c), "role": "static"}));
                        }
                    }
                    continue;
                }
                "label" => {
                    let text = e.get("text").and_then(Value::as_str).unwrap_or("");
                    let mut cap = h * 0.8;
                    let tw = text_w(text, cap);
                    if tw > w && w > 0.0 {
                        cap *= w / tw;
                    }
                    labels.push(json!({"text": text, "x": n(x), "y": pyround(y + h / 2.0 + cap / 2.0),
                        "cap": pyround1(cap / GAME_H), "align": "left", "colour": rgbv(col.unwrap_or([235, 235, 240]))}));
                    continue;
                }
                "alert" => {
                    alert = Some([x, y, x + w, y + h]);
                    continue;
                }
                "popup" => {
                    popup = Some([x, y, x + w, y + h]);
                    continue;
                }
                "tyres" | "wears" => {
                    let corner = e["corner"].as_str().unwrap_or("fl");
                    let c2 = &corner[corner.len().saturating_sub(2)..];
                    let sw = format!("{}{c2}", if k == "tyres" { "t" } else { "w" });
                    if e.get("textOnly").and_then(Value::as_bool).unwrap_or(false) {
                        // 2.3.11: the number itself in its band's colour, no cell (the Red Bull's); "plain": its own colour
                        let leaf = format!("{}{c2}", if k == "tyres" { "t_" } else { "w_" });
                        let plain = e.get("plain").and_then(Value::as_bool).unwrap_or(false);
                        let own = match col {
                            Some(v) if plain && v != [255, 255, 255] => rgbv(v),
                            _ => Value::Null,
                        };
                        let mut v = value(&sw, &leaf, if k == "tyres" { "108" } else { "100%" }, x, y, w, h, "centre", own, "OSD_24_bold");
                        if plain {
                            values.push(Value::Object(v));
                            continue;
                        }
                        v.insert("switch".into(), json!(sw));
                        v.insert("colours".into(), if k == "tyres" { tyre_text_colours() } else { wear_text_colours() });
                        values.push(Value::Object(v));
                        continue;
                    }
                    pic.rect(x, y, x + w, y + h, 0);
                    let mut b = json!({"rect": rect, "colour": [0, 0, 0], "role": if k == "tyres" { "tband" } else { "wband" }, "switch": sw});
                    if radius != 0.0 {
                        b["round"] = n(radius);
                    }
                    boxes.push(b);
                    let leaf = format!("{}{c2}", if k == "tyres" { "t_" } else { "w_" });
                    let ch = (h * 0.55).min(80.0);
                    let mut v = value(&sw, &leaf, if k == "tyres" { "108" } else { "100%" }, x + 8.0, y, w - 16.0, ch, "centre", Value::Null, "OSD_24_bold");
                    v.insert("switch".into(), json!(sw));
                    v.insert("colours".into(), json!({"k": INK, "n": null}));
                    v.insert("y".into(), json!(pyround(y + h / 2.0 + ch / 2.0)));
                    values.push(Value::Object(v));
                    continue;
                }
                "battery" | "fuelbar" => {
                    let solid = e.get("solid").and_then(Value::as_bool).unwrap_or(false);
                    let default_n = if k == "battery" { 20.0 } else { 7.0 };
                    let segs_n = if solid { 50 } else { (e.get("segments").and_then(Value::as_f64).filter(|v| *v != 0.0).unwrap_or(default_n) as i64).max(1) as usize };
                    let gap = if solid || segs_n == 1 { 0.0 } else { 4.0 };
                    let vertical = e.get("vertical").and_then(Value::as_bool).unwrap_or(k == "fuelbar");
                    let segs = segments(x, y, w, h, segs_n, gap, vertical);
                    pic.rect(x, y, x + w, y + h, 0);
                    boxes.push(json!({"rect": rect, "colour": rgbv(rgb(e.get("track")).unwrap_or([46, 57, 47])), "role": "static"}));
                    let axis = if vertical { "v" } else { "h" };
                    if k == "battery" {
                        let lit = rgb(e.get("colour")).unwrap_or([67, 202, 0]);
                        let ot = if e.get("otMode").and_then(Value::as_str) == Some("none") { lit } else { rgb(e.get("otColour")).unwrap_or([40, 112, 255]) };
                        bars.push(json!({"segs": segs, "lit": lit, "unlit": null, "ot": ot, "axis": axis}));
                    } else {
                        let lit = rgb(e.get("colour")).unwrap_or([245, 220, 40]);
                        bars.push(json!({"segs": segs, "lit": lit, "unlit": null, "kind": "fuel", "axis": axis}));
                    }
                    continue;
                }
                "ers" => {
                    pic.rect(x, y, x + w, y + h, 0);
                    boxes.push(json!({"rect": rect, "colour": rgbv(rgb(e.get("track")).unwrap_or([36, 36, 36])), "role": "static"}));
                    // 2.3.11: its own colours, and one box for both (blue deploying, red harvesting) as an option
                    let (dc, hc) = (rgbv(rgb(e.get("colour")).unwrap_or([99, 224, 240])), rgbv(rgb(e.get("harvestColour")).unwrap_or([166, 43, 64])));
                    let (hh, hw) = ((h / 2.0).floor(), (w / 2.0).floor());
                    if e.get("oneBox").and_then(Value::as_bool).unwrap_or(false) {
                        boxes.push(json!({"rect": rect, "colour": dc, "role": "kdep"}));
                        boxes.push(json!({"rect": rect, "colour": hc, "role": "khar"}));
                    } else if h >= w {
                        boxes.push(json!({"rect": [n(x), n(y), n(x + w), n(y + hh)], "colour": dc, "role": "kdep"}));
                        boxes.push(json!({"rect": [n(x), n(y + hh), n(x + w), n(y + h)], "colour": hc, "role": "khar"}));
                    } else {
                        boxes.push(json!({"rect": [n(x + hw), n(y), n(x + w), n(y + h)], "colour": dc, "role": "kdep"}));
                        boxes.push(json!({"rect": [n(x), n(y), n(x + hw), n(y + h)], "colour": hc, "role": "khar"}));
                    }
                    continue;
                }
                "deploy" => { // 2.2.10: the deployment left this lap: its track, the bar over it
                    pic.rect(x, y, x + w, y + h, 0);
                    boxes.push(json!({"rect": rect, "colour": rgbv(rgb(e.get("track")).unwrap_or([22, 69, 0])), "role": "static"}));
                    boxes.push(json!({"rect": rect, "colour": rgbv(rgb(e.get("colour")).unwrap_or([67, 202, 0])), "role": "deploy"}));
                    continue;
                }
                "straight" => {
                    pic.rect(x, y, x + w, y + h, 0);
                    boxes.push(json!({"rect": rect, "colour": rgbv(col.unwrap_or([255, 255, 255])), "active": [180, 71, 223], "role": "mode"}));
                    labels.push(json!({"text": "STRAIGHT", "x": n(x + w / 2.0), "y": pyround(y + h / 2.0 + (h * 0.55).min(80.0) / 2.0),
                        "cap": pyround1((h * 0.55).min(80.0).min((w - 16.0) / text_w("STRAIGHT", 1.0)) / GAME_H), "align": "centre", "colour": "ink"}));
                    continue;
                }
                "overtake" => {
                    pic.rect(x, y, x + w, y + h, 0);
                    let off = rgb(e.get("colour")).unwrap_or([38, 43, 54]);
                    let mut b = json!({"rect": rect, "colour": off, "role": "ot", "off": off,
                        "avail": rgb(e.get("availColour")).unwrap_or([22, 63, 143]), "on": rgb(e.get("onColour")).unwrap_or([40, 112, 255])});
                    if radius != 0.0 {
                        b["round"] = n(radius);
                    }
                    boxes.push(b);
                    let cap = (h * 0.55).min(80.0).min((w - 16.0) / text_w("OVERTAKE", 1.0));
                    labels.push(json!({"text": "OVERTAKE", "x": n(x + w / 2.0), "y": pyround(y + h / 2.0 + cap / 2.0),
                        "cap": pyround1(cap / GAME_H), "align": "centre", "colour": [255, 255, 255]}));
                    continue;
                }
                "pedals" => { // 2.3.11: the throttle / brake light: its off colour, green on throttle, red on brake
                    pic.rect(x, y, x + w, y + h, 0);
                    let mut b = json!({"rect": rect, "colour": rgb(e.get("colour")).unwrap_or([67, 202, 0]), "role": "pedal",
                        "off": rgb(e.get("track")).unwrap_or([30, 30, 34]), "brake": rgb(e.get("brakeColour")).unwrap_or([225, 40, 40])});
                    if radius != 0.0 {
                        b["round"] = n(radius);
                    }
                    boxes.push(b);
                    continue;
                }
                "picture" => {
                    // a grey picture (lines, outlines) painted into the page picture; a coloured one isn't built yet
                    let src = e.get("src").and_then(Value::as_str).unwrap_or("");
                    let decoded = src
                        .strip_prefix("data:image/")
                        .and_then(|s| s.split_once(','))
                        .map(|(_, b)| b)
                        .ok_or(())
                        .and_then(|b| img::base64_decode(b).map_err(|_| ()))
                        .and_then(|d| img::decode_png_gray(&d).map_err(|_| ()));
                    match decoded {
                        Ok((g, true)) => {
                            let g = g.resize((w as usize).max(1), (h as usize).max(1));
                            pic.paste_over(&g, x as i64, y as i64, 8);
                        }
                        _ => warn.push("pictures: only grey ones (lines, outlines) are built yet; a coloured one is left out".into()),
                    }
                    continue;
                }
                "car" => {
                    car_rect = car_rect.or(Some([x, y, x + w, y + h]));
                    continue;
                }
                _ => {}
            }
            // the coloured cells: the box's role and colour, its number's leaf and widest text
            let cell: Option<(Value, String, &str)> = match k {
                "lastsec" => Some((json!({"role": "lastsec", "colour": [180, 71, 223]}), "fp_sec".into(), "S3")),
                "deltabox" => Some((json!({"role": "delta", "colour": [67, 202, 0]}), "fp_delta".into(), "-0.213")),
                "fuelbox" => Some((json!({"role": "fuel", "colour": rgb(e.get("colour")).unwrap_or([67, 202, 0])}), "fuel".into(), "+0.42")), // 2.3.11
                "sectors" => {
                    let c = e["corner"].as_str().unwrap_or("s1");
                    let nn = &c[c.len() - 1..];
                    Some((json!({"role": format!("sector{nn}"), "colour": [180, 71, 223]}), format!("s{nn}"), "1:23.456"))
                }
                "scstatus" => {
                    if !sc {
                        continue; // black away from a safety car (the page's own background)
                    }
                    Some((json!({"role": "static", "colour": [255, 230, 0]}), "fp_scshort".into(), "VSC"))
                }
                _ => None,
            };
            if let Some((b0, leaf, sample)) = cell {
                pic.rect(x, y, x + w, y + h, 0);
                let mut b = json!({"rect": rect});
                for (a, v) in b0.as_object().unwrap() {
                    b[a] = v.clone();
                }
                if radius != 0.0 {
                    b["round"] = n(radius);
                }
                boxes.push(b);
                let cap = (h * 0.55).min(80.0);
                let mut v = value(k, &leaf, sample, x + 8.0, y, w - 16.0, cap, "centre", Value::Null, "OSD_24_bold");
                let vc = v["cap"].as_f64().unwrap();
                v.insert("y".into(), json!(pyround(y + h / 2.0 + vc * GAME_H / 2.0)));
                v.insert("dark".into(), json!(true));
                values.push(Value::Object(v));
                continue;
            }
            if let Some((leaf, sample)) = leaf_of(k) {
                let style = if k == "gear" { "OSD_80_bold" } else { "OSD_24_bold" };
                let mut c = match col {
                    None | Some([255, 255, 255]) => Value::Null,
                    Some(v) => rgbv(v),
                };
                let dark = col.map(|v| *v.iter().max().unwrap() < 40).unwrap_or(false);
                // 2.3.11: "plain": its own colour only (no green / red sign colours, no compound colours)
                let plain = e.get("plain").and_then(Value::as_bool).unwrap_or(false);
                let mut extra: Vec<(&str, Value)> = Vec::new();
                if let Some((s, cols)) = sign_of(k).filter(|_| !dark && !plain) {
                    extra = vec![("switch", json!(s)), ("colours", cols)];
                    c = Value::Null;
                }
                if k == "tyn" && !plain {
                    extra = vec![("switch", json!("ty")), ("colours", json!({"s": [235, 55, 45], "m": [246, 216, 85], "h": null, "i": [60, 190, 60], "w": [40, 110, 255], "n": null}))];
                    c = Value::Null;
                }
                if k == "soc" && e.get("otBlue").and_then(Value::as_bool).unwrap_or(false) {
                    extra = vec![("switch", json!("otv")), ("colours", json!({"b": [79, 155, 255], "n": c}))];
                    c = Value::Null;
                }
                let align = e.get("align").and_then(Value::as_str).filter(|s| !s.is_empty()).unwrap_or("right");
                let mut v = value(k, leaf, sample, x, y, w, h, align, c, style);
                for (a, b) in extra {
                    v.insert(a.into(), b);
                }
                if sign_of(k).is_some() && dark {
                    v.insert("colour".into(), Value::Null);
                    v.insert("dark".into(), json!(true));
                }
                values.push(Value::Object(v));
                continue;
            }
            warn.push(format!("{k}: not in the build yet, left out"));
        }
        let name = format!("{st}_pic.png");
        pages.insert(st.to_string(), json!({"bg": [0, 0, 0], "pic": name, "ink": null, "boxes": boxes, "bars": bars, "values": values, "labels": labels}));
        pictures.push((name, pic));
    }
    let al = alert.unwrap_or([140.0, 160.0, 1140.0, 560.0]);
    let (aw, ah) = (al[2] - al[0], al[3] - al[1]);
    let cx = (al[0] + al[2]) / 2.0;
    let big = pyround1(71f64.min(ah * 0.2).min(aw / 12.0));
    let pp = popup.unwrap_or([0.0, 0.0, 1280.0, 720.0]);
    let ppv = json!([n(pp[0]), n(pp[1]), n(pp[2]), n(pp[3])]);
    let alv = json!([n(al[0]), n(al[1]), n(al[2]), n(al[3])]);
    let car = car_rect.map(|c| json!([n(c[0]), n(c[1]), n(c[2]), n(c[3])])).unwrap_or(json!([1270, 710, 1280, 720]));
    let spec = json!({
        "id": sid, "label": label, "release": true, "format": 2, "sc_bar": false, "labels_as_pictures": true, "ink": INK,
        "car": car,
        "popup": ppv, "popup_colours": {"blue": [17, 0, 255], "red": [215, 0, 0]}, "popup_tones": ["light"],
        "popup_text": {"title": {"x": 640, "y": 300, "cap": 71}, "value": {"x": 640, "y": 480, "cap": 71}},
        "alert": alv, "flag_area": alv,
        "alert_colours": {"blue": [17, 0, 255], "amber": [255, 219, 47], "red": [215, 0, 0], "white": [240, 240, 244], "green": [67, 202, 0]},
        "alert_text": {
            "l1": {"x": n(cx), "y": pyround(al[1] + ah * 0.42), "cap": big, "y_small": pyround(al[1] + ah * 0.42), "cap_small": pyround1(big * 0.65)},
            "l2": {"x": n(cx), "y": pyround(al[1] + ah * 0.78), "cap": big, "y_small": pyround(al[1] + ah * 0.7), "cap_small": pyround1(big * 0.65)},
            "one": {"x": n(cx), "y": pyround(al[1] + ah * 0.6), "cap": pyround1(big * 0.85)}},
        "pages": pages,
    });
    // 2.3.10: drawn in the game's font here (widths and label pictures), so the live text gets its size correction
    let mut spec = spec;
    if GAME_W.get().is_some() {
        spec["live_scale"] = json!(LIVE_SCALE);
    }
    warn.sort();
    warn.dedup();
    Ok(Screen { spec, pictures, notes: warn })
}
