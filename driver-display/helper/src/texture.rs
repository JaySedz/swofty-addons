//! Textures, materials and material bindings for the dash, ported from tools/texture.py.
//!
//! A texture is white with its shape in the alpha channel (as the game's own LCD icons are, tinted by the material's
//! colour), written as the game's UI texture resources: <name>.tif.image (GfxSurfaceRes: a 40-byte head and the BC7
//! blocks) and <name>.tif (GfxSRVResource: a 24-byte head and the image's name). The BC7 encoder writes mode 6 only:
//! white at both ends, the endpoints differing in alpha, 4-bit indices to the nearest step of the 16-step ramp.

const W4: [i32; 16] = [0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64]; // BC7 4-bit weights

fn block(alphas: &[u8; 16]) -> [u8; 16] {
    let lo = *alphas.iter().min().unwrap() as i32;
    let hi = *alphas.iter().max().unwrap() as i32;
    let ramp: Vec<i32> = W4.iter().map(|w| ((64 - w) * lo + w * hi + 32) >> 6).collect();
    // the nearest step (the first of equally near ones, as Python's min over range(16))
    let mut idx: Vec<u32> = alphas
        .iter()
        .map(|a| {
            let mut best = 0usize;
            for i in 1..16 {
                if (ramp[i] - *a as i32).abs() < (ramp[best] - *a as i32).abs() {
                    best = i;
                }
            }
            best as u32
        })
        .collect();
    let (mut a0, mut a1) = (lo as u32, hi as u32);
    if idx[0] >= 8 {
        // the anchor's index must have its top bit clear: swap the endpoints
        std::mem::swap(&mut a0, &mut a1);
        idx = idx.iter().map(|i| 15 - i).collect();
    }
    let (p0, p1) = (a0 & 1, a1 & 1);
    let mut bits: u128 = 1 << 6; // mode 6: six zero bits, then a one
    let mut n = 7u32;
    let mut put = |v: u32, width: u32| {
        bits |= ((v & ((1 << width) - 1)) as u128) << n;
        n += width;
    };
    for _ in 0..3 {
        put(127, 7);
        put(127, 7);
    }
    put(a0 >> 1, 7);
    put(a1 >> 1, 7);
    put(p0, 1);
    put(p1, 1);
    put(idx[0], 3);
    for i in &idx[1..] {
        put(*i, 4);
    }
    debug_assert_eq!(n, 128);
    bits.to_le_bytes()
}

/// BC7 blocks for a w x h alpha image (row by row); w and h multiples of 4.
pub fn bc7_white(alpha: &[u8], w: usize, h: usize) -> Vec<u8> {
    assert!(w % 4 == 0 && h % 4 == 0);
    let mut out = Vec::with_capacity(w * h);
    let mut empty: Option<[u8; 16]> = None;
    for by in (0..h).step_by(4) {
        for bx in (0..w).step_by(4) {
            let mut a = [0u8; 16];
            for y in 0..4 {
                for x in 0..4 {
                    a[y * 4 + x] = alpha[(by + y) * w + bx + x];
                }
            }
            if a.iter().all(|v| *v == 0) {
                let e = *empty.get_or_insert_with(|| block(&a));
                out.extend_from_slice(&e);
            } else {
                out.extend_from_slice(&block(&a));
            }
        }
    }
    out
}

fn u32s(v: &[u32]) -> Vec<u8> {
    v.iter().flat_map(|x| x.to_le_bytes()).collect()
}

pub fn surface_head(w: u32, h: u32) -> Vec<u8> {
    u32s(&[2, 264, 70, w, h, 1, 1, 1, 0, 0])
}

/// A texture view (GfxSRVResource): dimension 5 (a plain texture) or 6 with one slice of an array.
pub fn view(image_name: &str, slice_index: Option<u32>) -> Vec<u8> {
    let mut d = match slice_index {
        None => u32s(&[5, 70, 0, 1, 0, 0]),
        Some(i) => u32s(&[6, 70, 0, 1, i, 1]),
    };
    d.extend_from_slice(image_name.as_bytes());
    d.push(0);
    d
}

pub const STOCK_TEXTURE: &[u8] = b"eaid://ui_package/art/textures/small_white.tif";

fn replace_all(hay: &[u8], from: &[u8], to: &[u8]) -> Vec<u8> {
    let mut out = Vec::with_capacity(hay.len());
    let mut i = 0;
    while i < hay.len() {
        if hay[i..].starts_with(from) {
            out.extend_from_slice(to);
            i += from.len();
        } else {
            out.push(hay[i]);
            i += 1;
        }
    }
    out
}

/// lcd_default.material with another texture view (a 46-character path) and colour (0..255 each); uber turns on
/// me_useUberData (the float at 0xF8).
pub fn material(stock: &[u8], view_name: &str, rgba: &[u8], uber: bool) -> Result<Vec<u8>, String> {
    let new = view_name.as_bytes();
    if new.len() != STOCK_TEXTURE.len() {
        return Err(format!("texture path {view_name} isn't {} characters", STOCK_TEXTURE.len()));
    }
    let mut d = replace_all(stock, STOCK_TEXTURE, new);
    let put = |d: &mut Vec<u8>, o: usize, f: f32| d[o..o + 4].copy_from_slice(&f.to_le_bytes());
    for i in 0..3 {
        put(&mut d, 0xD4 + 4 * i, rgba[i] as f32 / 255.0);
    }
    put(&mut d, 0xE0, if rgba.len() > 3 { rgba[3] as f32 / 255.0 } else { 1.0 });
    if uber {
        put(&mut d, 0xF8, 1.0);
    }
    Ok(d)
}

/// A material binding (GfxMatBindRes, .emb): mesh slot name -> material path.
pub fn binding(entries: &[(String, String)]) -> Vec<u8> {
    let (mut names, mut mats) = (Vec::new(), Vec::new());
    let (mut no, mut mo) = (std::collections::HashMap::new(), std::collections::HashMap::new());
    let mut nmats = 0u32;
    let mut pairs = Vec::new();
    for (nm, mt) in entries {
        if !no.contains_key(nm) {
            no.insert(nm.clone(), names.len() as u32);
            names.extend_from_slice(nm.as_bytes());
            names.push(0);
        }
        if !mo.contains_key(mt) {
            mo.insert(mt.clone(), mats.len() as u32);
            mats.extend_from_slice(mt.as_bytes());
            mats.push(0);
            nmats += 1;
        }
        pairs.push((no[nm], mo[mt]));
    }
    let mut d = u32s(&[entries.len() as u32, nmats, 8 * entries.len() as u32 + names.len() as u32]);
    for (a, b) in pairs {
        d.extend(u32s(&[a, b]));
    }
    d.extend(names);
    d.extend(mats);
    d
}
