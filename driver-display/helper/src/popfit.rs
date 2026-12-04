//! 2.1.3: the pop-up and alert texts sized from their boxes (tools/pop_fit.py, the same rule; keep them alike), so a
//! Dash Editor screen's pop-up / alert area of any size gets text that fits it.

use serde_json::{json, Map, Value};

const MAX_CAP: f64 = 71.0; // the game won't build text past scale 1.9
const CHAR_W: f64 = 1.1;
const TITLE: (f64, f64) = (8.0, 11.0);
const VALUE: (f64, f64) = (6.0, 13.0);
const LINE: (f64, f64) = (7.0, 13.0);
const LINE_H: f64 = 0.36;
const ONE_H: f64 = 0.5;

fn round1(x: f64) -> f64 {
    (x * 10.0).round_ties_even() / 10.0
}

fn cap(w: f64, h_limit: f64, chars: f64) -> f64 {
    let pad = 10f64.max(0.05 * w);
    round1(4f64.max(MAX_CAP.min(h_limit).min((w - 2.0 * pad) / (chars * CHAR_W))))
}

fn line(x: f64, centre: f64, w: f64, h_limit: f64, steps: (f64, f64), keep: Option<&Value>) -> Value {
    let big = cap(w, h_limit, steps.0);
    let small = big.min(cap(w, h_limit, steps.1));
    let mut o = Map::new();
    o.insert("x".into(), json!(round1(x)));
    o.insert("y".into(), json!((centre + big * 0.55).round_ties_even() as i64));
    o.insert("cap".into(), json!(big));
    o.insert("y_small".into(), json!((centre + small * 0.55).round_ties_even() as i64));
    o.insert("cap_small".into(), json!(small));
    if let Some(c) = keep.and_then(|k| k.get("colour")).filter(|c| !c.is_null()) {
        o.insert("colour".into(), c.clone());
    }
    Value::Object(o)
}

fn two(y0: f64, y1: f64, c1: f64, c2: f64) -> (f64, f64) {
    let (mid, h) = ((y0 + y1) / 2.0, y1 - y0);
    let off = (h * 0.19).min(0.62 * (c1 + c2));
    (mid - off, mid + off)
}

fn rect(v: &Value) -> Option<[f64; 4]> {
    let a = v.as_array()?;
    if a.len() != 4 {
        return None;
    }
    Some([a[0].as_f64()?, a[1].as_f64()?, a[2].as_f64()?, a[3].as_f64()?])
}

/// The spec with popup_text / alert_text worked out from popup / alert (and popup_back); colours kept.
pub fn fit(spec: &Value) -> Value {
    let mut s = spec.clone();
    if let Some([x0, y0, x1, y1]) = spec.get("popup").and_then(rect) {
        let (w, h) = (x1 - x0, y1 - y0);
        let old = spec.get("popup_text");
        let (kt, kv) = (old.and_then(|o| o.get("title")), old.and_then(|o| o.get("value")));
        let back = spec.get("popup_back").and_then(|b| b.get("rect")).and_then(rect);
        let pt = match back {
            Some(b) if b[2] - x1 > 40.0 => json!({
                "title": line((x0 + x1) / 2.0, (y0 + y1) / 2.0, w, h * ONE_H, TITLE, kt),
                "value": line((x1 + b[2]) / 2.0, (b[1] + b[3]) / 2.0, b[2] - x1, (b[3] - b[1]) * ONE_H, VALUE, kv),
            }),
            _ => {
                let (c1, c2) = two(y0, y1, cap(w, h * LINE_H, TITLE.0), cap(w, h * LINE_H, VALUE.0));
                json!({
                    "title": line((x0 + x1) / 2.0, c1, w, h * LINE_H, TITLE, kt),
                    "value": line((x0 + x1) / 2.0, c2, w, h * LINE_H, VALUE, kv),
                })
            }
        };
        s["popup_text"] = pt;
    }
    if let Some([x0, y0, x1, y1]) = spec.get("alert").and_then(rect) {
        let (w, h) = (x1 - x0, y1 - y0);
        let cx = (x0 + x1) / 2.0;
        let one = line(cx, (y0 + y1) / 2.0, w, h * ONE_H, LINE, None);
        let big = cap(w, h * LINE_H, LINE.0);
        let (c1, c2) = two(y0, y1, big, big);
        s["alert_text"] = json!({
            "l1": line(cx, c1, w, h * LINE_H, LINE, None),
            "l2": line(cx, c2, w, h * LINE_H, LINE, None),
            "one": {"x": one["x"], "y": one["y_small"], "cap": one["cap_small"]},
        });
    }
    s
}

/// 2.1.4: the full screens' (title, subtitle) scale factors for a flag area in canvas units (1670 x 942); 1 = the
/// full screen's own sizes (tools/pop_fit.py full, the same rule).
pub fn full(fa: [f64; 4]) -> (f64, f64) {
    let (w, h) = (fa[2] - fa[0], fa[3] - fa[1]);
    let room = w - 2.0 * 10f64.max(0.05 * w);
    let t = MAX_CAP.min(room / (15.0 * CHAR_W)).min(0.3 * h);
    let s = 35.5f64.min(room / (28.0 * CHAR_W)).min(0.15 * h);
    let r3 = |x: f64| (x * 1000.0).round_ties_even() / 1000.0;
    (r3(t / MAX_CAP), r3(s / 35.5))
}
