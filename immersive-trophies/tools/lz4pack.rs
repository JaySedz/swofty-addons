// Packs the larger mips of a texture into a .mipmaps file, as the game's own are: each level an LZ4 block, or stored
// when that is not smaller, largest first. Build tool of tools/stream_textures.py; not shipped.
//
//   rustc -O tools/lz4pack.rs -o build/lz4pack.exe
//   lz4pack <in.pixels> <bytes a 4x4 block> <width> <height> <largest size left out> <out.mipmaps>
//
// Prints a line for each level: compression (3 LZ4, 0 stored), offset, packed size, size.
use std::io::Write;
fn emit(out: &mut Vec<u8>, lit: &[u8], m: Option<(usize, usize)>) {
    let ml = m.map_or(0, |x| x.1 - 4);
    out.push(((lit.len().min(15) << 4) | ml.min(15)) as u8);
    let ext = |out: &mut Vec<u8>, n: usize| { if n >= 15 { let mut r = n - 15; while r >= 255 { out.push(255); r -= 255 } out.push(r as u8) } };
    ext(out, lit.len());
    out.extend_from_slice(lit);
    if let Some((o, _)) = m { out.extend_from_slice(&(o as u16).to_le_bytes()); ext(out, ml); }
}
// chained-hash match finder with one-step lazy matching
fn lz4(b: &[u8], depth: usize) -> Vec<u8> {
    let n = b.len();
    let mut out = Vec::with_capacity(n / 2);
    if n < 13 { emit(&mut out, b, None); return out; }
    let (mlimit, end) = (n - 12, n - 5);
    let mut head = vec![-1i32; 1 << 16];
    let mut prev = vec![-1i32; 1 << 16];
    let h = |i: usize| (u32::from_le_bytes([b[i], b[i + 1], b[i + 2], b[i + 3]]).wrapping_mul(2654435761) >> 16) as usize;
    let mut ins = 0usize;
    let mut find = |i: usize| -> (usize, usize) {
        while ins < i { let k = h(ins); prev[ins & 65535] = head[k]; head[k] = ins as i32; ins += 1; }
        let (mut best, mut off) = (0, 0);
        let mut c = head[h(i)];
        let mut d = depth;
        while c >= 0 && d > 0 && i - c as usize <= 65535 {
            let p = c as usize;
            if best == 0 || (i + best < end && b[p + best] == b[i + best]) {
                let mut l = 0;
                while i + l < end && b[p + l] == b[i + l] { l += 1 }
                if l >= 4 && l > best { best = l; off = i - p; if l > 512 { break } }
            }
            let q = prev[p & 65535];
            if q >= c { break }
            c = q; d -= 1;
        }
        (off, best)
    };
    let (mut i, mut a) = (0, 0);
    while i < mlimit {
        let (o, l) = find(i);
        if l < 4 { i += 1; continue }
        if l < 64 && i + 1 < mlimit { let (_, l2) = find(i + 1); if l2 > l + 1 { i += 1; continue } }
        emit(&mut out, &b[a..i], Some((o, l)));
        i += l; a = i;
    }
    emit(&mut out, &b[a..], None);
    out
}
fn main() {
    let a: Vec<String> = std::env::args().collect();
    let d = std::fs::read(&a[1]).unwrap();
    let n = |i: usize| a[i].parse::<usize>().unwrap();
    let (bpb, mut w, mut h, inl) = (n(2), n(3), n(4), n(5));
    let mut out = Vec::new();
    let mut p = 0;
    let mut desc = String::new();
    while w.max(h) > inl {
        let s = (w / 4).max(1) * (h / 4).max(1) * bpb;
        let z = lz4(&d[p..p + s], 64);
        let (c, x): (u8, &[u8]) = if z.len() < s { (3, &z) } else { (0, &d[p..p + s]) };
        desc += &format!("{c} {} {} {s}\n", out.len(), x.len());
        out.extend_from_slice(x);
        p += s; w /= 2; h /= 2;
    }
    std::fs::File::create(&a[6]).unwrap().write_all(&out).unwrap();
    print!("{desc}");
}
