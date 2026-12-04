//! Reading EGO ERPK (v3/v4) packages, ported from tools/erp.py: the resource entries and their fragments,
//! decompressed (zlib, zstd) or stored.

use std::io::Read;

pub struct Fragment {
    pub name: String,
    pub offset: usize,
    pub size: usize,
    pub flags: u32,
    pub comp: u8,
    pub packed: usize,
}

pub struct Entry {
    pub name: String,
    pub rtype: String,
    pub frags: Vec<Fragment>,
}

fn cstr(b: &[u8]) -> String {
    let end = b.iter().position(|c| *c == 0).unwrap_or(b.len());
    b[..end].iter().map(|c| *c as char).collect() // latin-1
}

fn rd<const N: usize>(f: &[u8], o: usize) -> Result<[u8; N], String> {
    f.get(o..o + N).map(|b| b.try_into().unwrap()).ok_or_else(|| format!("archive cut short at {o:#x}"))
}

pub fn entries(f: &[u8]) -> Result<Vec<Entry>, String> {
    if f.get(..4) != Some(b"ERPK") {
        return Err("not an ERPK archive".into());
    }
    let ver = u32::from_le_bytes(rd(f, 4)?);
    let data_off = u64::from_le_bytes(rd(f, 0x20)?) as usize;
    let nfiles = u32::from_le_bytes(rd(f, 0x30)?);
    let mut p = 0x38;
    let mut out = Vec::new();
    for _ in 0..nfiles {
        let elen = u32::from_le_bytes(rd(f, p)?) as usize;
        let start = p + 4;
        let idlen = u16::from_le_bytes(rd(f, start)?) as usize;
        let name = cstr(f.get(start + 2..start + 2 + idlen).ok_or("name past the end")?);
        let mut q = start + 2 + idlen;
        let rtype = cstr(f.get(q..q + 16).ok_or("type past the end")?);
        q += 16 + 4;
        let nfrag = *f.get(q).ok_or("past the end")?;
        q += 1;
        let mut frags = Vec::new();
        for _ in 0..nfrag {
            let fname = cstr(f.get(q..q + 4).ok_or("past the end")?);
            q += 4;
            let off = u64::from_le_bytes(rd(f, q)?) as usize;
            let size = u64::from_le_bytes(rd(f, q + 8)?) as usize;
            let flags = u32::from_le_bytes(rd(f, q + 16)?);
            q += 20;
            let (mut comp, mut packed) = (0u8, size);
            if ver > 2 {
                comp = f[q];
                packed = u64::from_le_bytes(rd(f, q + 1)?) as usize;
                q += 9;
            }
            frags.push(Fragment { name: fname, offset: data_off + off, size, flags, comp, packed });
        }
        p = start + elen;
        out.push(Entry { name, rtype, frags });
    }
    Ok(out)
}

pub fn fragment(f: &[u8], fr: &Fragment) -> Result<Vec<u8>, String> {
    let raw = f.get(fr.offset..fr.offset + fr.packed).ok_or("fragment past the end")?;
    match fr.comp {
        1 => {
            let mut out = Vec::with_capacity(fr.size);
            flate2::read::ZlibDecoder::new(raw).read_to_end(&mut out).map_err(|e| e.to_string())?;
            Ok(out)
        }
        17 => {
            let mut out = Vec::with_capacity(fr.size);
            ruzstd::decoding::StreamingDecoder::new(raw)
                .map_err(|e| e.to_string())?
                .read_to_end(&mut out)
                .map_err(|e| e.to_string())?;
            if out.len() != fr.size {
                return Err(format!("zstd fragment came to {} bytes, not {}", out.len(), fr.size));
            }
            Ok(out)
        }
        _ => Ok(raw.to_vec()), // 0 / 0x91: stored
    }
}
