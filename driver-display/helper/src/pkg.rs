//! The game's "!pkg" serialisation (UI layouts .idf and templates .ui), ported from tools/pkgfmt.py.
//!
//! Layout: "!pkg" u32 0, ptr root, ptr table-array. Containers: "!idi" (dict: u32 count|flags, then
//! {u32 key string offset, u32 value, u32 fnv1a32(key)} sorted by hash) and "!ili" (list: u32 count|flags, then u32
//! values). A value with bit 31 set is the absolute offset of a container; otherwise it is (table << 24) | index into
//! the typed tables listed by "!vca": table 0 is the string pool "!sbi" (index = byte offset of a length-prefixed,
//! NUL-terminated string), the rest are "!vbi" blocks: 4-char type, count, stride, data.
//!
//! assemble() lays a tree out as the game (and pkgfmt.assemble) does: containers breadth first, dict entries in hash
//! order, strings and table values in first-use order, tables in first-use order; vec3 and rgba values are never
//! shared (every use gets its own entry, as in the game's files).

use std::collections::HashMap;

#[derive(Clone, Debug, PartialEq)]
pub enum Node {
    Dict(Dict),
    List(List),
    Str(String),
    U64(u64),
    Quat([f32; 4]),
    U32(u32),
    Vec3([f32; 4]),
    Shnm([u8; 16]),
    F32(f32),
    Bool(u8),
    I32(i32),
    Vec4([f32; 4]),
    Rgba([u8; 4]),
    U8(u8),
    U16(u16),
    I64(i64),
}

#[derive(Clone, Debug, PartialEq, Default)]
pub struct Dict {
    pub flags: u8,
    pub items: Vec<(String, Node)>,
}

#[derive(Clone, Debug, PartialEq, Default)]
pub struct List {
    pub flags: u8,
    pub items: Vec<Node>,
}

impl Dict {
    pub fn new() -> Dict {
        Dict { flags: 1, items: Vec::new() }
    }
    pub fn get(&self, k: &str) -> Option<&Node> {
        self.items.iter().find(|(a, _)| a == k).map(|(_, b)| b)
    }
    pub fn get_mut(&mut self, k: &str) -> Option<&mut Node> {
        self.items.iter_mut().find(|(a, _)| a == k).map(|(_, b)| b)
    }
    /// Replaces the value of k, or adds it at the end.
    pub fn set(&mut self, k: &str, v: Node) {
        match self.items.iter_mut().find(|(a, _)| a == k) {
            Some(e) => e.1 = v,
            None => self.items.push((k.to_owned(), v)),
        }
    }
}

impl Node {
    pub fn as_dict(&self) -> Option<&Dict> {
        if let Node::Dict(d) = self { Some(d) } else { None }
    }
    pub fn as_dict_mut(&mut self) -> Option<&mut Dict> {
        if let Node::Dict(d) = self { Some(d) } else { None }
    }
    pub fn as_list(&self) -> Option<&List> {
        if let Node::List(l) = self { Some(l) } else { None }
    }
    pub fn as_list_mut(&mut self) -> Option<&mut List> {
        if let Node::List(l) = self { Some(l) } else { None }
    }
    pub fn as_str(&self) -> Option<&str> {
        if let Node::Str(s) = self { Some(s) } else { None }
    }
    /// The type tag of a leaf (the table it lives in).
    fn tag(&self) -> &'static str {
        match self {
            Node::Str(_) => "str",
            Node::U64(_) => "ui64",
            Node::Quat(_) => "quat",
            Node::U32(_) => "ui32",
            Node::Vec3(_) => "vec3",
            Node::Shnm(_) => "shnm",
            Node::F32(_) => "fp32",
            Node::Bool(_) => "bool",
            Node::I32(_) => "si32",
            Node::Vec4(_) => "vec4",
            Node::Rgba(_) => "rgba",
            Node::U8(_) => "ui08",
            Node::U16(_) => "ui16",
            Node::I64(_) => "si64",
            Node::Dict(_) | Node::List(_) => "",
        }
    }
    /// Bytes of a leaf in its table.
    fn bytes(&self) -> Vec<u8> {
        let f4 = |v: &[f32; 4]| v.iter().flat_map(|x| x.to_le_bytes()).collect::<Vec<u8>>();
        match self {
            Node::U64(v) => v.to_le_bytes().to_vec(),
            Node::Quat(v) | Node::Vec3(v) | Node::Vec4(v) => f4(v),
            Node::U32(v) => v.to_le_bytes().to_vec(),
            Node::Shnm(v) => v.to_vec(),
            Node::F32(v) => v.to_le_bytes().to_vec(),
            Node::Bool(v) | Node::U8(v) => vec![*v],
            Node::I32(v) => v.to_le_bytes().to_vec(),
            Node::Rgba(v) => v.to_vec(),
            Node::U16(v) => v.to_le_bytes().to_vec(),
            Node::I64(v) => v.to_le_bytes().to_vec(),
            _ => unreachable!(),
        }
    }
    /// A key that is equal for values Python's table index treats as one (0.0 and -0.0 are equal there).
    fn dedup_key(&self) -> Vec<u8> {
        let z = |x: f32| if x == 0.0 { 0.0f32 } else { x };
        match self {
            Node::Quat(v) | Node::Vec3(v) | Node::Vec4(v) => v.iter().flat_map(|x| z(*x).to_le_bytes()).collect(),
            Node::F32(v) => z(*v).to_le_bytes().to_vec(),
            _ => self.bytes(),
        }
    }
}

fn stride(tag: &str) -> usize {
    match tag {
        "ui64" | "si64" => 8,
        "quat" | "vec3" | "shnm" | "vec4" => 16,
        "ui32" | "fp32" | "si32" | "rgba" => 4,
        "bool" | "ui08" => 1,
        "ui16" => 2,
        _ => panic!("unknown table {tag}"),
    }
}

pub fn fnv1a(b: &[u8]) -> u32 {
    let mut h: u32 = 0x811c9dc5;
    for c in b {
        h = (h ^ *c as u32).wrapping_mul(0x01000193);
    }
    h
}

fn u32_at(d: &[u8], o: usize) -> Result<u32, String> {
    d.get(o..o + 4).map(|b| u32::from_le_bytes(b.try_into().unwrap())).ok_or_else(|| format!("past the end at {o:#x}"))
}

pub fn read(d: &[u8]) -> Result<Node, String> {
    if d.get(..4) != Some(b"!pkg") {
        return Err("not a !pkg file".into());
    }
    let root_p = (u32_at(d, 8)? & 0x7fffffff) as usize;
    let vca_p = (u32_at(d, 12)? & 0x7fffffff) as usize;
    if d.get(vca_p..vca_p + 4) != Some(b"!vca") {
        return Err("no !vca table list".into());
    }
    let n = u32_at(d, vca_p + 4)? as usize;
    let mut ptrs = Vec::new();
    for i in 0..n {
        ptrs.push((u32_at(d, vca_p + 8 + 4 * i)? & 0x7fffffff) as usize);
    }
    let pool = ptrs[0] + 8;
    let mut order = vec![String::from("str")];
    let mut tables: Vec<(usize, usize)> = vec![(0, 0)]; // (data start, stride) per table
    for p in &ptrs[1..] {
        if d.get(*p..*p + 4) != Some(b"!vbi") {
            return Err(format!("no !vbi at {p:#x}"));
        }
        let name = String::from_utf8_lossy(&d[p + 4..p + 8]).into_owned();
        let st = u32_at(d, p + 12)? as usize;
        order.push(name);
        tables.push((p + 16, st));
    }
    let s = |off: usize| -> Result<String, String> {
        let n = *d.get(pool + off).ok_or("string past the end")? as usize;
        Ok(String::from_utf8_lossy(&d[pool + off + 1..pool + off + 1 + n]).into_owned())
    };
    fn leaf(tag: &str, b: &[u8]) -> Node {
        let f = |i: usize| f32::from_le_bytes(b[i..i + 4].try_into().unwrap());
        let f4 = || [f(0), f(4), f(8), f(12)];
        match tag {
            "ui64" => Node::U64(u64::from_le_bytes(b[..8].try_into().unwrap())),
            "quat" => Node::Quat(f4()),
            "ui32" => Node::U32(u32::from_le_bytes(b[..4].try_into().unwrap())),
            "vec3" => Node::Vec3(f4()),
            "shnm" => Node::Shnm(b[..16].try_into().unwrap()),
            "fp32" => Node::F32(f(0)),
            "bool" => Node::Bool(b[0]),
            "si32" => Node::I32(i32::from_le_bytes(b[..4].try_into().unwrap())),
            "vec4" => Node::Vec4(f4()),
            "rgba" => Node::Rgba(b[..4].try_into().unwrap()),
            "ui08" => Node::U8(b[0]),
            "ui16" => Node::U16(u16::from_le_bytes(b[..2].try_into().unwrap())),
            "si64" => Node::I64(i64::from_le_bytes(b[..8].try_into().unwrap())),
            _ => panic!("unknown table {tag}"),
        }
    }
    fn node(d: &[u8], o: usize, ctx: &dyn Fn(u32) -> Result<Node, String>,
            s: &dyn Fn(usize) -> Result<String, String>) -> Result<Node, String> {
        let w = u32_at(d, o + 4)?;
        let (n, fl) = ((w & 0xffffff) as usize, (w >> 24) as u8);
        match d.get(o..o + 4) {
            Some(b"!idi") => {
                let mut r = Dict { flags: fl, items: Vec::with_capacity(n) };
                for i in 0..n {
                    let k = u32_at(d, o + 8 + 12 * i)? as usize;
                    let v = u32_at(d, o + 12 + 12 * i)?;
                    let h = u32_at(d, o + 16 + 12 * i)?;
                    let key = s(k)?;
                    if fnv1a(key.as_bytes()) != h {
                        return Err(format!("key {key} hash mismatch"));
                    }
                    r.items.push((key, ctx(v)?));
                }
                Ok(Node::Dict(r))
            }
            Some(b"!ili") => {
                let mut r = List { flags: fl, items: Vec::with_capacity(n) };
                for i in 0..n {
                    r.items.push(ctx(u32_at(d, o + 8 + 4 * i)?)?);
                }
                Ok(Node::List(r))
            }
            _ => Err(format!("unknown chunk at {o:#x}")),
        }
    }
    // values: containers recursively, leaves from their tables
    fn value(d: &[u8], v: u32, order: &[String], tables: &[(usize, usize)],
             s: &dyn Fn(usize) -> Result<String, String>) -> Result<Node, String> {
        if v & 0x80000000 != 0 {
            let ctx = |x: u32| value(d, x, order, tables, s);
            return node(d, (v & 0x7fffffff) as usize, &ctx, s);
        }
        let (t, i) = ((v >> 24) as usize, (v & 0xffffff) as usize);
        if t == 0 {
            return Ok(Node::Str(s(i)?));
        }
        let (start, st) = tables.get(t).copied().ok_or("table index past the list")?;
        let tag = order[t].as_str();
        let at = start + i * st;
        Ok(leaf(tag, d.get(at..at + stride(tag)).ok_or("value past the end")?))
    }
    value(d, 0x80000000 | root_p as u32, &order, &tables, &s)
}

/// A container's entries in file order: a dict's by key hash (stable for equal hashes).
fn items(c: &Node) -> Vec<(Option<&str>, &Node)> {
    match c {
        Node::Dict(d) => {
            let mut v: Vec<(Option<&str>, &Node)> = d.items.iter().map(|(k, b)| (Some(k.as_str()), b)).collect();
            v.sort_by_key(|(k, _)| fnv1a(k.unwrap().as_bytes()));
            v
        }
        Node::List(l) => l.items.iter().map(|b| (None, b)).collect(),
        _ => Vec::new(),
    }
}

pub fn assemble(root: &Node) -> Vec<u8> {
    let mut pool: Vec<u8> = Vec::new();
    let mut strings: HashMap<String, u32> = HashMap::new();
    let mut tnames: Vec<&'static str> = Vec::new();
    let mut tables: HashMap<&'static str, Vec<Vec<u8>>> = HashMap::new();
    let mut index: HashMap<&'static str, HashMap<Vec<u8>, u32>> = HashMap::new();
    let mut leafref: HashMap<*const Node, u32> = HashMap::new();
    let mut sidx = |x: &str, pool: &mut Vec<u8>, strings: &mut HashMap<String, u32>| -> u32 {
        if let Some(i) = strings.get(x) {
            return *i;
        }
        let at = pool.len() as u32;
        let b = x.as_bytes();
        pool.push(b.len() as u8);
        pool.extend_from_slice(b);
        pool.push(0);
        strings.insert(x.to_owned(), at);
        at
    };
    // breadth first: every container, its strings and leaves in first-use order
    let mut order: Vec<&Node> = Vec::new();
    let mut q: Vec<&Node> = vec![root];
    while !q.is_empty() {
        let mut nq = Vec::new();
        for c in q {
            order.push(c);
            for (k, b) in items(c) {
                if let Some(k) = k {
                    sidx(k, &mut pool, &mut strings);
                }
                match b {
                    Node::Dict(_) | Node::List(_) => nq.push(b),
                    Node::Str(s) => {
                        sidx(s, &mut pool, &mut strings);
                    }
                    _ => {
                        let t = b.tag();
                        if !tables.contains_key(t) {
                            tnames.push(t);
                            tables.insert(t, Vec::new());
                            index.insert(t, HashMap::new());
                        }
                        let tab = tables.get_mut(t).unwrap();
                        if t == "vec3" || t == "rgba" {
                            leafref.insert(b as *const Node, tab.len() as u32);
                            tab.push(b.bytes());
                        } else {
                            let ix = index.get_mut(t).unwrap();
                            let key = b.dedup_key();
                            if !ix.contains_key(&key) {
                                ix.insert(key, tab.len() as u32);
                                tab.push(b.bytes());
                            }
                        }
                    }
                }
            }
        }
        q = nq;
    }
    let mut off: HashMap<*const Node, u32> = HashMap::new();
    let mut pos: usize = 0x10;
    for c in &order {
        off.insert(*c as *const Node, pos as u32);
        let n = items(c).len();
        pos += 8 + if matches!(c, Node::Dict(_)) { 12 } else { 4 } * n;
    }
    let mut out = vec![0u8; pos];
    let tnum = |t: &str| (tnames.iter().position(|x| *x == t).unwrap() + 1) as u32;
    let r#ref = |b: &Node| -> u32 {
        match b {
            Node::Dict(_) | Node::List(_) => 0x80000000 | off[&(b as *const Node)],
            Node::Str(s) => strings[s.as_str()],
            _ => {
                let t = b.tag();
                let i = if t == "vec3" || t == "rgba" { leafref[&(b as *const Node)] } else { index[t][&b.dedup_key()] };
                (tnum(t) << 24) | i
            }
        }
    };
    let put = |out: &mut Vec<u8>, o: usize, v: u32| out[o..o + 4].copy_from_slice(&v.to_le_bytes());
    for c in &order {
        let o = off[&(*c as *const Node)] as usize;
        let it = items(c);
        match c {
            Node::Dict(d) => {
                out[o..o + 4].copy_from_slice(b"!idi");
                put(&mut out, o + 4, it.len() as u32 | ((d.flags as u32) << 24));
                for (i, (k, b)) in it.iter().enumerate() {
                    let k = k.unwrap();
                    put(&mut out, o + 8 + 12 * i, strings[k]);
                    put(&mut out, o + 12 + 12 * i, r#ref(b));
                    put(&mut out, o + 16 + 12 * i, fnv1a(k.as_bytes()));
                }
            }
            Node::List(l) => {
                out[o..o + 4].copy_from_slice(b"!ili");
                put(&mut out, o + 4, it.len() as u32 | ((l.flags as u32) << 24));
                for (i, (_, b)) in it.iter().enumerate() {
                    put(&mut out, o + 8 + 4 * i, r#ref(b));
                }
            }
            _ => {}
        }
    }
    let vca_at = out.len();
    let n_t = tnames.len() + 1;
    let mut hdr = Vec::new();
    hdr.extend_from_slice(b"!vca");
    hdr.extend_from_slice(&(n_t as u32).to_le_bytes());
    hdr.extend(std::iter::repeat(0u8).take(4 * n_t));
    let base = vca_at + hdr.len();
    let mut body = Vec::new();
    body.extend_from_slice(b"!sbi");
    body.extend_from_slice(&(pool.len() as u32).to_le_bytes());
    body.extend_from_slice(&pool);
    let mut ptrs = vec![base];
    for t in &tnames {
        let st = stride(t);
        let al = 4usize.max(st.min(16));
        while (base + body.len()) % al != 0 {
            body.push(0);
        }
        ptrs.push(base + body.len());
        body.extend_from_slice(b"!vbi");
        body.extend_from_slice(t.as_bytes());
        body.extend_from_slice(&(tables[t].len() as u32).to_le_bytes());
        body.extend_from_slice(&(st as u32).to_le_bytes());
        for v in &tables[t] {
            body.extend_from_slice(v);
        }
    }
    for (i, p) in ptrs.iter().enumerate() {
        hdr[8 + 4 * i..12 + 4 * i].copy_from_slice(&(0x80000000u32 | *p as u32).to_le_bytes());
    }
    while (base + body.len()) % 4 != 0 {
        body.push(0);
    }
    let mut res = out;
    res.extend_from_slice(&hdr);
    res.extend_from_slice(&body);
    res[..4].copy_from_slice(b"!pkg");
    res[4..8].copy_from_slice(&0u32.to_le_bytes());
    res[8..12].copy_from_slice(&0x80000010u32.to_le_bytes());
    res[12..16].copy_from_slice(&(0x80000000u32 | vca_at as u32).to_le_bytes());
    res
}
