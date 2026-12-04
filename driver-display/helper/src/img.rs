//! Grey (8-bit) pictures with the few PIL operations the build uses: rectangles (both edges included, as
//! ImageDraw.rectangle), rounded rectangles, pasting through a mask, Lanczos resizing, PNG in and out.

#[derive(Clone, Debug, PartialEq)]
pub struct Gray {
    pub w: usize,
    pub h: usize,
    pub px: Vec<u8>,
}

impl Gray {
    pub fn new(w: usize, h: usize, v: u8) -> Gray {
        Gray { w, h, px: vec![v; w * h] }
    }

    /// ImageDraw.rectangle([x0, y0, x1, y1], fill): every pixel from x0 to x1 and y0 to y1, both included, fractional
    /// edges cut toward zero (as PIL: 2.6 .. 10.6 fills 2 .. 10).
    pub fn rect(&mut self, x0: f64, y0: f64, x1: f64, y1: f64, v: u8) {
        let cl = |a: f64, n: usize| (a.trunc().max(0.0) as usize).min(n);
        let (xa, ya) = (cl(x0, self.w), cl(y0, self.h));
        let (xb, yb) = (cl(x1.trunc() + 1.0, self.w), cl(y1.trunc() + 1.0, self.h));
        for y in ya..yb {
            self.px[y * self.w + xa..y * self.w + xb.max(xa)].fill(v);
        }
    }

    /// ImageDraw.rounded_rectangle: the rectangle with quarter circles of radius r cut into its corners.
    pub fn rounded_rect(&mut self, x0: f64, y0: f64, x1: f64, y1: f64, r: f64, v: u8) {
        let r = r.min((x1 - x0) / 2.0).min((y1 - y0) / 2.0);
        if r < 1.0 {
            return self.rect(x0, y0, x1, y1, v);
        }
        let (xa, ya, xb, yb) = (x0.trunc() as i64, y0.trunc() as i64, x1.trunc() as i64, y1.trunc() as i64);
        for y in ya.max(0)..=yb.min(self.h as i64 - 1) {
            for x in xa.max(0)..=xb.min(self.w as i64 - 1) {
                let (fx, fy) = (x as f64 + 0.5, y as f64 + 0.5);
                let cx = if fx < x0 + r { x0 + r } else if fx > x1 + 1.0 - r { x1 + 1.0 - r } else { fx };
                let cy = if fy < y0 + r { y0 + r } else if fy > y1 + 1.0 - r { y1 + 1.0 - r } else { fy };
                if (fx - cx).powi(2) + (fy - cy).powi(2) <= r * r {
                    self.px[y as usize * self.w + x as usize] = v;
                }
            }
        }
    }

    /// src pasted at (x, y) wherever it is brighter than `above` (PIL: composite through a mask of src > above).
    pub fn paste_over(&mut self, src: &Gray, x: i64, y: i64, above: u8) {
        for sy in 0..src.h {
            let ty = y + sy as i64;
            if ty < 0 || ty >= self.h as i64 {
                continue;
            }
            for sx in 0..src.w {
                let tx = x + sx as i64;
                if tx < 0 || tx >= self.w as i64 {
                    continue;
                }
                let v = src.px[sy * src.w + sx];
                if v > above {
                    self.px[ty as usize * self.w + tx as usize] = v;
                }
            }
        }
    }

    /// Lanczos resized exactly as PIL's Image.resize(..., LANCZOS) does for an 'L' image: the same size returned as
    /// it is; otherwise a horizontal then a vertical pass, each with PIL's coefficients in 22-bit fixed point.
    pub fn resize(&self, w: usize, h: usize) -> Gray {
        if (w, h) == (self.w, self.h) {
            return self.clone();
        }
        let tmp = if w != self.w { resample_axis(&self.px, self.w, self.h, w, true) } else { self.px.clone() };
        let out = if h != self.h { resample_axis(&tmp, w, self.h, h, false) } else { tmp };
        Gray { w, h, px: out }
    }

    pub fn png(&self) -> Result<Vec<u8>, String> {
        let mut out = Vec::new();
        {
            let mut e = png::Encoder::new(&mut out, self.w as u32, self.h as u32);
            e.set_color(png::ColorType::Grayscale);
            e.set_depth(png::BitDepth::Eight);
            let mut wr = e.write_header().map_err(|x| x.to_string())?;
            wr.write_image_data(&self.px).map_err(|x| x.to_string())?;
        }
        Ok(out)
    }
}

// ---- PIL's resampling (libImaging/Resample.c), Lanczos, 8 bits a pixel
const PRECISION_BITS: u32 = 32 - 8 - 2;

fn sinc(x: f64) -> f64 {
    if x == 0.0 {
        return 1.0;
    }
    let x = x * std::f64::consts::PI;
    x.sin() / x
}

fn lanczos(x: f64) -> f64 {
    // truncated sinc: -3 <= x < 3
    if (-3.0..3.0).contains(&x) { sinc(x) * sinc(x / 3.0) } else { 0.0 }
}

/// precompute_coeffs + normalize_coeffs_8bpc: each output pixel's first input pixel, its count, its weights.
fn coeffs(in_size: usize, out_size: usize) -> (Vec<(usize, usize)>, Vec<Vec<i32>>) {
    let scale = in_size as f64 / out_size as f64;
    let filterscale = scale.max(1.0);
    let support = 3.0 * filterscale;
    let ss = 1.0 / filterscale;
    let (mut bounds, mut kk) = (Vec::with_capacity(out_size), Vec::with_capacity(out_size));
    for xx in 0..out_size {
        let center = (xx as f64 + 0.5) * scale;
        let mut xmin = (center - support + 0.5) as i64; // C's cast: toward zero
        if xmin < 0 {
            xmin = 0;
        }
        let mut xmax = (center + support + 0.5) as i64;
        if xmax > in_size as i64 {
            xmax = in_size as i64;
        }
        xmax -= xmin;
        let mut k: Vec<f64> = (0..xmax).map(|x| lanczos((x as f64 + xmin as f64 - center + 0.5) * ss)).collect();
        let ww: f64 = k.iter().sum();
        if ww != 0.0 {
            for v in k.iter_mut() {
                *v /= ww;
            }
        }
        let scaled = (1u64 << PRECISION_BITS) as f64;
        kk.push(k.iter().map(|c| if *c < 0.0 { (c * scaled - 0.5) as i32 } else { (c * scaled + 0.5) as i32 }).collect());
        bounds.push((xmin as usize, xmax as usize));
    }
    (bounds, kk)
}

fn clip8(v: i64) -> u8 {
    let v = v >> PRECISION_BITS;
    v.clamp(0, 255) as u8
}

/// One pass: horizontal (rows keep their count) or vertical (columns keep theirs).
fn resample_axis(src: &[u8], w: usize, h: usize, n: usize, horizontal: bool) -> Vec<u8> {
    let (bounds, kk) = coeffs(if horizontal { w } else { h }, n);
    let mut out = vec![0u8; if horizontal { n * h } else { w * n }];
    let half = 1i64 << (PRECISION_BITS - 1);
    if horizontal {
        for y in 0..h {
            for (xx, ((xmin, cnt), k)) in bounds.iter().zip(&kk).enumerate() {
                let mut ss = half;
                for x in 0..*cnt {
                    ss += src[y * w + x + xmin] as i64 * k[x] as i64;
                }
                out[y * n + xx] = clip8(ss);
            }
        }
    } else {
        for (yy, ((ymin, cnt), k)) in bounds.iter().zip(&kk).enumerate() {
            for x in 0..w {
                let mut ss = half;
                for y in 0..*cnt {
                    ss += src[(y + ymin) * w + x] as i64 * k[y] as i64;
                }
                out[yy * w + x] = clip8(ss);
            }
        }
    }
    out
}

/// A PNG decoded to grey (PIL's convert('L'): L = (R*19595 + G*38470 + B*7471 + 0x8000) >> 16; alpha dropped),
/// and whether it was grey already (no colour channel differing by more than 16).
pub fn decode_png_gray(data: &[u8]) -> Result<(Gray, bool), String> {
    let mut dec = png::Decoder::new(data);
    dec.set_transformations(png::Transformations::EXPAND | png::Transformations::STRIP_16);
    let mut r = dec.read_info().map_err(|e| e.to_string())?;
    let mut buf = vec![0u8; r.output_buffer_size()];
    let info = r.next_frame(&mut buf).map_err(|e| e.to_string())?;
    let (w, h) = (info.width as usize, info.height as usize);
    let ch = match info.color_type {
        png::ColorType::Grayscale => 1,
        png::ColorType::GrayscaleAlpha => 2,
        png::ColorType::Rgb => 3,
        png::ColorType::Rgba => 4,
        png::ColorType::Indexed => return Err("an indexed PNG wasn't expanded".into()),
    };
    let mut px = Vec::with_capacity(w * h);
    let mut grey = true;
    for i in 0..w * h {
        let p = &buf[i * ch..]; // 8 bits a channel (16 stripped): rows have no padding
        if ch <= 2 {
            px.push(p[0]);
        } else {
            let (r_, g, b) = (p[0] as u32, p[1] as u32, p[2] as u32);
            if r_.abs_diff(g) > 16 || g.abs_diff(b) > 16 {
                grey = false;
            }
            px.push(((r_ * 19595 + g * 38470 + b * 7471 + 0x8000) >> 16) as u8);
        }
    }
    Ok((Gray { w, h, px }, grey))
}

/// A PNG's alpha (PIL's convert('RGBA').getchannel('A')): 255 where the picture has no alpha channel.
pub fn decode_png_alpha(data: &[u8]) -> Result<Gray, String> {
    let mut dec = png::Decoder::new(data);
    dec.set_transformations(png::Transformations::EXPAND | png::Transformations::STRIP_16);
    let mut r = dec.read_info().map_err(|e| e.to_string())?;
    let mut buf = vec![0u8; r.output_buffer_size()];
    let info = r.next_frame(&mut buf).map_err(|e| e.to_string())?;
    let (w, h) = (info.width as usize, info.height as usize);
    let (ch, a) = match info.color_type {
        png::ColorType::GrayscaleAlpha => (2, Some(1)),
        png::ColorType::Rgba => (4, Some(3)),
        png::ColorType::Grayscale => (1, None),
        png::ColorType::Rgb => (3, None),
        png::ColorType::Indexed => return Err("an indexed PNG wasn't expanded".into()),
    };
    let px = (0..w * h).map(|i| a.map(|k| buf[i * ch + k]).unwrap_or(255)).collect();
    Ok(Gray { w, h, px })
}

impl Gray {
    /// PIL's getbbox(): the box (x0, y0, x1, y1) of the non-zero pixels, None when there are none.
    pub fn bbox(&self) -> Option<(usize, usize, usize, usize)> {
        let (mut x0, mut y0, mut x1, mut y1) = (usize::MAX, usize::MAX, 0, 0);
        for y in 0..self.h {
            for x in 0..self.w {
                if self.px[y * self.w + x] != 0 {
                    x0 = x0.min(x);
                    y0 = y0.min(y);
                    x1 = x1.max(x + 1);
                    y1 = y1.max(y + 1);
                }
            }
        }
        if x0 == usize::MAX { None } else { Some((x0, y0, x1, y1)) }
    }

    /// PIL's crop: past the picture's edge reads as 0.
    pub fn crop(&self, x0: i64, y0: i64, x1: i64, y1: i64) -> Gray {
        let (w, h) = ((x1 - x0).max(0) as usize, (y1 - y0).max(0) as usize);
        let mut out = Gray::new(w, h, 0);
        for y in 0..h {
            let sy = y0 + y as i64;
            if sy < 0 || sy >= self.h as i64 {
                continue;
            }
            for x in 0..w {
                let sx = x0 + x as i64;
                if sx >= 0 && sx < self.w as i64 {
                    out.px[y * w + x] = self.px[sy as usize * self.w + sx as usize];
                }
            }
        }
        out
    }

    /// A text layer (coverage 0..255) laid over the picture as PIL draws text in white: its blend of ink 255 by the
    /// coverage (DIV255 rounding, as libImaging's fill_mask_L).
    pub fn blend_white(&mut self, layer: &Gray) {
        for (o, m) in self.px.iter_mut().zip(&layer.px) {
            if *m != 0 {
                let t = *o as u32 * (255 - *m as u32) + 255 * *m as u32 + 128;
                *o = ((t + (t >> 8)) >> 8) as u8;
            }
        }
    }
}

/// Standard base64 (the editor's data: URLs).
pub fn base64_decode(s: &str) -> Result<Vec<u8>, String> {
    let val = |c: u8| -> Option<u32> {
        Some(match c {
            b'A'..=b'Z' => c - b'A',
            b'a'..=b'z' => c - b'a' + 26,
            b'0'..=b'9' => c - b'0' + 52,
            b'+' => 62,
            b'/' => 63,
            _ => return None,
        } as u32)
    };
    let mut out = Vec::with_capacity(s.len() * 3 / 4);
    let (mut acc, mut bits) = (0u32, 0);
    for c in s.bytes() {
        if c == b'=' || c.is_ascii_whitespace() {
            continue;
        }
        acc = (acc << 6) | val(c).ok_or("not base64")?;
        bits += 6;
        if bits >= 8 {
            bits -= 8;
            out.push((acc >> bits) as u8);
            acc &= (1 << bits) - 1;
        }
    }
    Ok(out)
}
