//! The wheel screen's two files edited as the build does (tools/build_ui.py): the layout (lcd_display.idf: scene
//! nodes) and the template (race_assets_f1.ui: the lcd_modern widgets that drive them), plus the steps that run on
//! both before writing: the game's own wheel elements taken out (strip_stock), the coloured widgets and their nodes put
//! first (order_widgets, order_nodes), and the launcher's archive rule (archive_check).

use crate::pkg::{self, Dict, List, Node};
use crate::pyrand::{PyRandom, djb2};
use std::collections::{BTreeSet, HashMap, HashSet};

fn d<'a>(n: &'a Node, k: &str) -> Option<&'a Node> {
    n.as_dict()?.get(k)
}

fn name_of(n: &Node) -> &str {
    d(n, "name").and_then(Node::as_str).unwrap_or("")
}

fn lst(items: Vec<Node>) -> Node {
    Node::List(List { flags: 0, items })
}

fn dict(items: Vec<(&str, Node)>) -> Node {
    Node::Dict(Dict { flags: 1, items: items.into_iter().map(|(k, v)| (k.to_owned(), v)).collect() })
}

fn s(v: &str) -> Node {
    Node::Str(v.to_owned())
}

// ------------------------------------------------------------------ layout (.idf)
pub struct Layout {
    pub root: Node,
}

/// Every scene node under (and including) n, depth first, as Layout.nodes().
fn walk_nodes<'a>(n: &'a Node, out: &mut Vec<&'a Node>) {
    out.push(n);
    if let Some(Node::List(l)) = d(n, "children") {
        for c in &l.items {
            walk_nodes(c, out);
        }
    }
}

/// The path (child indices from the scene) of the first node named name, depth first.
fn find_path(n: &Node, name: &str, path: &mut Vec<usize>) -> bool {
    if name_of(n) == name {
        return true;
    }
    if let Some(Node::List(l)) = d(n, "children") {
        for (i, c) in l.items.iter().enumerate() {
            path.push(i);
            if find_path(c, name, path) {
                return true;
            }
            path.pop();
        }
    }
    false
}

/// Python's Layout.param: the named parameter's value set (when given), or a new parameter added.
pub fn set_param(n: &mut Node, key: &str, value: Node) {
    let params = n.as_dict_mut().unwrap().get_mut("params").and_then(Node::as_list_mut).expect("node has params");
    for p in params.items.iter_mut() {
        if d(p, "name").and_then(Node::as_str) == Some(key) {
            p.as_dict_mut().unwrap().set("value", value);
            return;
        }
    }
    params.items.push(dict(vec![("value", value), ("name", s(key))]));
}

pub fn get_param<'a>(n: &'a Node, key: &str) -> Option<&'a Node> {
    d(n, "params")?.as_list()?.items.iter().find(|p| d(p, "name").and_then(Node::as_str) == Some(key)).and_then(|p| d(p, "value"))
}

fn vec3(n: &Node, k: &str) -> [f32; 4] {
    match d(n, k) {
        Some(Node::Vec3(v)) | Some(Node::Vec4(v)) | Some(Node::Quat(v)) => *v, // a mesh's extents are vec4
        _ => [0.0; 4],
    }
}

pub const RECT_LIKE: &str = "divider_horizontal_4";

impl Layout {
    pub fn read(data: &[u8]) -> Result<Layout, String> {
        Ok(Layout { root: pkg::read(data)? })
    }

    pub fn scene0(&self) -> &Node {
        &d(&self.root, "scenelist").and_then(Node::as_list).expect("scenelist").items[0]
    }
    fn scene0_mut(&mut self) -> &mut Node {
        &mut self.root.as_dict_mut().unwrap().get_mut("scenelist").and_then(Node::as_list_mut).expect("scenelist").items[0]
    }
    pub fn scene(&self) -> &Node {
        d(self.scene0(), "scene").expect("scene")
    }
    pub fn scene_mut(&mut self) -> &mut Node {
        self.scene0_mut().as_dict_mut().unwrap().get_mut("scene").expect("scene")
    }
    pub fn children_mut(&mut self) -> &mut List {
        self.scene_mut().as_dict_mut().unwrap().get_mut("children").and_then(Node::as_list_mut).expect("children")
    }

    pub fn nodes(&self) -> Vec<&Node> {
        let mut v = Vec::new();
        walk_nodes(self.scene(), &mut v);
        v
    }

    pub fn node(&self, name: &str) -> Result<&Node, String> {
        self.nodes().into_iter().find(|n| name_of(n) == name).ok_or_else(|| format!("no node {name}"))
    }

    pub fn node_mut(&mut self, name: &str) -> Result<&mut Node, String> {
        let mut path = Vec::new();
        if !find_path(self.scene(), name, &mut path) {
            return Err(format!("no node {name}"));
        }
        let mut n = self.scene_mut();
        for i in path {
            n = &mut n.as_dict_mut().unwrap().get_mut("children").and_then(Node::as_list_mut).unwrap().items[i];
        }
        Ok(n)
    }

    pub fn hide(&mut self, name: &str) -> Result<(), String> {
        self.move_node(name, None, Some(60.0), None, None)
    }

    pub fn move_node(&mut self, name: &str, x: Option<f64>, y: Option<f64>, sx: Option<f64>, sy: Option<f64>) -> Result<(), String> {
        let n = self.node_mut(name)?;
        let (mut p, mut sc) = (vec3(n, "position"), vec3(n, "scale"));
        if let Some(v) = x { p[0] = v as f32 }
        if let Some(v) = y { p[1] = v as f32 }
        if let Some(v) = sx { sc[0] = v as f32 }
        if let Some(v) = sy { sc[1] = v as f32 }
        let dd = n.as_dict_mut().unwrap();
        dd.set("position", Node::Vec3(p));
        dd.set("scale", Node::Vec3(sc));
        Ok(())
    }

    fn fresh_copy(&self, like: &str, name: &str, keep_anim: bool, rng: &mut PyRandom) -> Result<Node, String> {
        let mut n = self.node(like)?.clone();
        let dd = n.as_dict_mut().unwrap();
        dd.set("name", s(name));
        dd.set("elementId", Node::U32(djb2(name)));
        dd.set("children", lst(vec![]));
        if !keep_anim {
            dd.set("anims", lst(vec![]));
        }
        set_param(&mut n, "guid", Node::Str(rng.uuid4()));
        Ok(n)
    }

    /// A new text element cloned from an existing one (Layout.add_text).
    #[allow(clippy::too_many_arguments)]
    pub fn add_text(&mut self, name: &str, like: &str, x: f64, y: f64, style: Option<&str>, width: Option<f64>,
                    layer: Option<i32>, keep_anim: bool, halign: Option<&str>, rng: &mut PyRandom) -> Result<(), String> {
        let mut n = self.fresh_copy(like, name, keep_anim, rng)?;
        if let Some(st) = style.filter(|v| !v.is_empty()) {
            set_param(&mut n, "style", s(st));
        }
        if let Some(w) = width {
            set_param(&mut n, "boxWidth", Node::F32(w as f32));
        }
        if let Some(l) = layer {
            set_param(&mut n, "eLayer.layer", Node::I32(l));
        }
        if let Some(h) = halign.filter(|v| !v.is_empty()) {
            set_param(&mut n, "halign", s(h));
        }
        let mut p = vec3(&n, "position");
        p[0] = x as f32;
        p[1] = y as f32;
        n.as_dict_mut().unwrap().set("position", Node::Vec3(p));
        self.register(n)
    }

    /// A new rectangle with its bottom left corner at (x, y), w wide and h high, drawn with the mesh of `like`.
    #[allow(clippy::too_many_arguments)]
    pub fn add_rect(&mut self, name: &str, x: f64, y: f64, w: f64, h: f64, layer: i32, like: Option<&str>,
                    keep_anim: bool, rng: &mut PyRandom) -> Result<(), String> {
        let src = self.node(like.unwrap_or(RECT_LIKE))?;
        let g = &d(src, "geoms").and_then(Node::as_list).ok_or("no geoms")?.items[0];
        let (mn, mx) = (vec3(g, "extentsmin"), vec3(g, "extentsmax"));
        let mut n = self.fresh_copy(like.unwrap_or(RECT_LIKE), name, keep_anim, rng)?;
        set_param(&mut n, "eLayer.layer", Node::I32(layer));
        let sx = w / (mx[0] as f64 - mn[0] as f64);
        let sz = h / (mx[2] as f64 - mn[2] as f64);
        let mut p = vec3(&n, "position");
        p[0] = (x - mn[0] as f64 * sx) as f32;
        p[1] = (y + mx[2] as f64 * sz) as f32;
        let mut sc = vec3(&n, "scale");
        sc[0] = sx as f32;
        sc[2] = sz as f32;
        let dd = n.as_dict_mut().unwrap();
        dd.set("position", Node::Vec3(p));
        dd.set("scale", Node::Vec3(sc));
        self.register(n)
    }

    /// 2.2.6: a node made by the caller, added at the top level (Layout._register)
    pub fn add_node(&mut self, n: Node) -> Result<(), String> {
        self.register(n)
    }

    /// 2.1.7: an empty node (a copy of the stock eNull) at the origin, a parent for nodes another switch hides with it
    /// (Layout.add_null).
    pub fn add_null(&mut self, name: &str, rng: &mut PyRandom) -> Result<(), String> {
        let mut n = self.fresh_copy("ers_null", name, false, rng)?;
        let mut p = vec3(&n, "position");
        p[0] = 0.0;
        p[1] = 0.0;
        p[2] = 0.0;
        n.as_dict_mut().unwrap().set("position", Node::Vec3(p));
        self.register(n)
    }

    /// 2.1.7: moves a top-level node under parent (Layout.reparent).
    pub fn reparent(&mut self, child: &str, parent: &str) -> Result<(), String> {
        let kids = self.children_mut();
        let i = kids.items.iter().position(|x| name_of(x) == child).ok_or_else(|| format!("no top-level node {child}"))?;
        let n = kids.items.remove(i);
        let par = self.node_mut(parent)?;
        par.as_dict_mut().unwrap().get_mut("children").and_then(Node::as_list_mut).ok_or("no children")?.items.push(n);
        Ok(())
    }

    fn register(&mut self, n: Node) -> Result<(), String> {
        let name = name_of(&n).to_owned();
        if self.nodes().iter().any(|m| name_of(m) == name) {
            return Err(format!("node {name} exists"));
        }
        self.children_mut().items.push(n);
        let mut vals: BTreeSet<u32> = BTreeSet::new();
        if let Some(Node::List(l)) = d(self.scene0(), "nodeidlookup") {
            for x in &l.items {
                if let Node::U32(v) = x {
                    vals.insert(*v);
                }
            }
        }
        vals.insert(djb2(&name));
        self.scene0_mut().as_dict_mut().unwrap().set("nodeidlookup", lst(vals.into_iter().map(Node::U32).collect()));
        Ok(())
    }

    pub fn encode(&self) -> Vec<u8> {
        pkg::assemble(&self.root)
    }
}

// ------------------------------------------------------------------ template (.ui)
pub fn near_white(c: &[u8]) -> bool {
    c.iter().take(3).min().copied().unwrap_or(0) >= 220
}

/// (r, g, b[, a]) 0..255 -> the widget property colourOverride.
pub fn rgba(c: &[u8]) -> Node {
    let a = if c.len() > 3 { c[3] } else { 255 };
    dict(vec![("value", Node::Rgba([c[0], c[1], c[2], a]))])
}

pub struct Template {
    pub root: Node,
    pub ids: HashSet<u32>,
    lcd_at: usize,
}

fn collect_ids(c: &Node, out: &mut HashSet<u32>) {
    match c {
        Node::Dict(dd) => {
            for (k, b) in &dd.items {
                match b {
                    Node::Dict(_) | Node::List(_) => collect_ids(b, out),
                    Node::U32(v) if k == "id" => {
                        out.insert(*v);
                    }
                    _ => {}
                }
            }
        }
        Node::List(l) => {
            for b in &l.items {
                if matches!(b, Node::Dict(_) | Node::List(_)) {
                    collect_ids(b, out);
                }
            }
        }
        _ => {}
    }
}

fn widget_name(w: &Node) -> Option<&str> {
    d(&w.as_list()?.items[0], "name").and_then(Node::as_str)
}

impl Template {
    pub fn read(data: &[u8]) -> Result<Template, String> {
        let root = pkg::read(data)?;
        let lcd_at = d(&root, "Templates")
            .and_then(Node::as_list)
            .and_then(|l| l.items.iter().position(|t| t.as_list().and_then(|x| d(&x.items[0], "name")).and_then(Node::as_str) == Some("lcd_modern")))
            .ok_or("no lcd_modern template")?;
        let mut ids = HashSet::new();
        collect_ids(&root, &mut ids);
        Ok(Template { root, ids, lcd_at })
    }

    pub fn widgets(&self) -> &List {
        let t = &d(&self.root, "Templates").and_then(Node::as_list).unwrap().items[self.lcd_at];
        t.as_list().unwrap().items[1].as_list().unwrap()
    }
    pub fn widgets_mut(&mut self) -> &mut List {
        let t = &mut self.root.as_dict_mut().unwrap().get_mut("Templates").and_then(Node::as_list_mut).unwrap().items[self.lcd_at];
        t.as_list_mut().unwrap().items[1].as_list_mut().unwrap()
    }

    pub fn widget(&self, name: &str) -> Result<&Node, String> {
        self.widgets().items.iter().find(|w| widget_name(w) == Some(name)).ok_or_else(|| format!("no widget {name}"))
    }

    pub fn bind_text(&mut self, widget: &str, dbentry: &str, value: &str) -> Result<(), String> {
        let w = self.widgets_mut().items.iter_mut().find(|w| widget_name(w) == Some(widget)).ok_or("no widget")?;
        w.as_list_mut().unwrap().items[0].as_dict_mut().unwrap().set("text", dict(vec![("value", s(value)), ("dbentry", s(dbentry))]));
        Ok(())
    }

    fn new_id(&mut self, rng: &mut PyRandom) -> u32 {
        let mut nid = rng.getrandbits32();
        while self.ids.contains(&nid) {
            nid = rng.getrandbits32();
        }
        self.ids.insert(nid);
        nid
    }

    // 2.1.7: "parent/child" is a path down from a top-level node
    fn node_paths(nodes: &[&str]) -> Node {
        lst(nodes.iter().map(|n| lst(n.split('/').map(|p| dict(vec![("nodeId", Node::U32(djb2(p))), ("debugName", s(p))])).collect())).collect())
    }

    /// A label widget showing the text at dbentry in node (Template.add_label).
    #[allow(clippy::too_many_arguments)]
    pub fn add_label(&mut self, name: &str, node: &str, dbentry: &str, like: &str, value: &str, colour: Option<&[u8]>,
                     visible: Option<&str>, loc: bool, rng: &mut PyRandom) -> Result<(), String> {
        let mut w = self.widget(like)?.clone();
        let id = self.new_id(rng);
        let props = w.as_list_mut().unwrap().items[0].as_dict_mut().unwrap();
        props.set("id", Node::U32(id));
        props.set("name", s(name));
        props.set("nameId", Node::U32(djb2(name)));
        let mut text = vec![("value", s(value)), ("dbentry", s(dbentry))];
        if loc {
            text.push(("isloctag", Node::Bool(1)));
        }
        props.set("text", dict(text));
        props.items.retain(|(k, _)| k != "colourOverride");
        if let Some(c) = colour.filter(|c| !near_white(c)) {
            props.set("colourOverride", rgba(c));
        }
        if let Some(v) = visible {
            props.set("visible", dict(vec![("value", Node::Bool(0)), ("dbentry", s(v))]));
        }
        w.as_list_mut().unwrap().items[4] = Self::node_paths(&[node]);
        self.widgets_mut().items.push(w);
        Ok(())
    }

    /// A widget anywhere in the file, by name (Template.find_any).
    pub fn find_any(&self, name: &str) -> Result<&Node, String> {
        fn walk<'a>(c: &'a Node, name: &str) -> Option<&'a Node> {
            if let Node::List(l) = c {
                if l.items.len() >= 5 {
                    if let Node::Dict(p) = &l.items[0] {
                        if p.get("name").and_then(Node::as_str) == Some(name) && p.get("type").is_some() {
                            return Some(c);
                        }
                    }
                }
            }
            let kids: Vec<&Node> = match c {
                Node::List(l) => l.items.iter().collect(),
                Node::Dict(dd) => dd.items.iter().map(|(_, v)| v).collect(),
                _ => vec![],
            };
            kids.into_iter().filter(|x| matches!(x, Node::Dict(_) | Node::List(_))).find_map(|x| walk(x, name))
        }
        walk(&self.root, name).ok_or_else(|| format!("no widget {name} anywhere"))
    }

    /// A group widget over nodes (Template.add_group).
    #[allow(clippy::too_many_arguments)]
    pub fn add_group(&mut self, name: &str, nodes: &[&str], dbentry: Option<&str>, negate: bool, colour: Option<&[u8]>,
                     texture: Option<&str>, texture_db: Option<&str>, rng: &mut PyRandom) -> Result<(), String> {
        let mut w = self.find_any("ers_bar_deploy_used_bg")?.clone();
        let id = self.new_id(rng);
        let mut props: Vec<(String, Node)> = vec![
            ("id".into(), Node::U32(id)), ("version".into(), Node::U32(0)), ("type".into(), Node::U32(1346849109))];
        if let Some(t) = texture {
            props.insert(0, ("textureOverride".into(), dict(vec![("value", s(t))])));
        }
        if let Some(t) = texture_db {
            props.insert(0, ("textureOverride".into(), dict(vec![("value", s("")), ("dbentry", s(t))])));
        }
        if let Some(c) = colour.filter(|c| !near_white(c)) {
            props.push(("colourOverride".into(), rgba(c)));
        }
        let mut vis = match dbentry {
            None => vec![("value", Node::Bool(1))],
            Some(db) => vec![("value", Node::Bool(0)), ("dbentry", s(db))],
        };
        if negate {
            vis.insert(0, ("dbentrynegate", Node::Bool(1)));
        }
        props.push(("visible".into(), dict(vis)));
        props.push(("nameId".into(), Node::U32(djb2(name))));
        props.push(("name".into(), s(name)));
        let wl = w.as_list_mut().unwrap();
        wl.items[0] = Node::Dict(Dict { flags: 1, items: props });
        wl.items[4] = Self::node_paths(nodes);
        self.widgets_mut().items.push(w);
        Ok(())
    }

    /// 2.2.6: an animation widget (the stock ers_deploy's kind) playing node's clip to the 0..1 value at dbentry
    /// (Template.add_fraction).
    pub fn add_fraction(&mut self, name: &str, node: &str, dbentry: &str, rng: &mut PyRandom) -> Result<(), String> {
        let mut w = self.find_any("ers_deploy")?.clone();
        let id = self.new_id(rng);
        let props = w.as_list_mut().unwrap().items[0].as_dict_mut().unwrap();
        props.set("id", Node::U32(id));
        props.set("nameId", Node::U32(djb2(name)));
        props.set("name", s(name));
        props.set("fraction", dict(vec![("value", Node::F32(0.0)), ("dbentry", s(dbentry))]));
        w.as_list_mut().unwrap().items[4] = Self::node_paths(&[node]);
        self.widgets_mut().items.push(w);
        Ok(())
    }

    pub fn encode(&self) -> Vec<u8> {
        pkg::assemble(&self.root)
    }
}

// ------------------------------------------------------------------ steps on both files
fn has_node_id(x: &Node) -> bool {
    matches!(x, Node::Dict(dd) if dd.get("nodeId").is_some())
}

/// The game's own wheel elements out of the layout (keep: those other templates name), their widgets' node paths
/// with them (strip_stock). Returns (elements removed, nodes removed, paths dropped).
pub fn strip_stock(lcd: &mut Layout, tpl: &mut Template, keep: &HashSet<String>) -> (usize, usize, usize) {
    let kids: Vec<Node> = lcd.children_mut().items.clone();
    let gone: Vec<bool> = kids.iter().map(|k| !name_of(k).starts_with("rd_") && !keep.contains(name_of(k))).collect();
    let mut hashes = HashSet::new();
    for (k, g) in kids.iter().zip(&gone) {
        if *g {
            let mut v = Vec::new();
            walk_nodes(k, &mut v);
            hashes.extend(v.iter().map(|n| djb2(name_of(n))));
        }
    }
    let n_gone = gone.iter().filter(|g| **g).count();
    let kept: Vec<Node> = kids.into_iter().zip(&gone).filter(|(_, g)| !**g).map(|(k, _)| k).collect();
    lcd.scene_mut().as_dict_mut().unwrap().set("children", lst(kept));
    let all: BTreeSet<u32> = lcd.nodes().iter().map(|n| djb2(name_of(n))).collect();
    lcd.scene0_mut().as_dict_mut().unwrap().set("nodeidlookup", lst(all.into_iter().map(Node::U32).collect()));
    let mut dropped = 0;
    fn walk(c: &mut Node, hashes: &HashSet<u32>, dropped: &mut usize) {
        if let Node::List(l) = c {
            let paths = !l.items.is_empty()
                && l.items.iter().all(|x| matches!(x, Node::List(_)))
                && l.items.iter().any(|x| x.as_list().unwrap().items.iter().any(has_node_id));
            if paths {
                let before = l.items.len();
                l.items.retain(|x| {
                    !x.as_list().unwrap().items.iter().any(|dd| match d(dd, "nodeId") {
                        Some(Node::U32(v)) => hashes.contains(v),
                        Some(_) => false,
                        None => false,
                    })
                });
                *dropped += before - l.items.len();
                return;
            }
        }
        let kids: Vec<&mut Node> = match c {
            Node::List(l) => l.items.iter_mut().collect(),
            Node::Dict(dd) => dd.items.iter_mut().map(|(_, v)| v).collect(),
            _ => vec![],
        };
        for x in kids {
            if matches!(x, Node::Dict(_) | Node::List(_)) {
                walk(x, hashes, dropped);
            }
        }
    }
    for w in tpl.widgets_mut().items.iter_mut() {
        if !widget_name(w).map(|n| n.starts_with("rd_")).unwrap_or(false) {
            walk(w, &hashes, &mut dropped);
        }
    }
    (n_gone, hashes.len(), dropped)
}

fn coloured(w: &Node) -> bool {
    d(&w.as_list().unwrap().items[0], "colourOverride").is_some()
}

/// The coloured widgets first (order_widgets). Returns (last of every car's, last of the Ferrari copies).
pub fn order_widgets(tpl: &mut Template) -> (i64, i64) {
    let ws = std::mem::take(&mut tpl.widgets_mut().items);
    let is_ours = |w: &Node| widget_name(w).map(|n| n.starts_with("rd_")).unwrap_or(false);
    let (ours, stock): (Vec<Node>, Vec<Node>) = ws.into_iter().partition(|w| is_ours(w));
    let ferrari = |w: &Node| widget_name(w).unwrap_or("").ends_with("_f_w");
    let first = |w: &Node| {
        let n = widget_name(w).unwrap_or("");
        ["rd_row_", "rd_pop_", "rd_full_", "rd_mode_", "rd_fl_", "rd_sc_bar"].iter().any(|p| n.starts_with(p))
    };
    let col0: Vec<&Node> = ours.iter().filter(|w| coloured(w) && !ferrari(w)).collect();
    let colf0: Vec<&Node> = ours.iter().filter(|w| coloured(w) && ferrari(w)).collect();
    let mut col: Vec<Node> = col0.iter().chain(&colf0).filter(|w| first(w)).map(|w| (*w).clone()).collect();
    col.extend(col0.iter().filter(|w| !first(w)).map(|w| (*w).clone()));
    let col_f: Vec<Node> = colf0.iter().filter(|w| !first(w)).map(|w| (*w).clone()).collect();
    let rest: Vec<Node> = ours.iter().filter(|w| !coloured(w)).cloned().collect();
    let last = col.len() as i64 - 1;
    let last_f = last + col_f.len() as i64;
    let items = &mut tpl.widgets_mut().items;
    items.extend(col);
    items.extend(col_f);
    items.extend(rest);
    items.extend(stock);
    (last, last_f)
}

/// The nodes the coloured widgets drive first, in the widgets' order (order_nodes). Returns (last node of every
/// car's, last of the Ferrari copies).
pub fn order_nodes(lcd: &mut Layout, tpl: &Template) -> (i64, i64) {
    let kids: Vec<Node> = lcd.children_mut().items.clone();
    let by_name: HashMap<String, usize> = kids.iter().enumerate().map(|(i, k)| (name_of(k).to_owned(), i)).collect();
    let (mut first, mut seen) = (Vec::new(), HashSet::new());
    let mut last_every: i64 = -1;
    for w in &tpl.widgets().items {
        let props = &w.as_list().unwrap().items[0];
        if d(props, "colourOverride").is_none() || d(props, "name").is_none() {
            continue;
        }
        for path in &w.as_list().unwrap().items[4].as_list().unwrap().items {
            for dd in &path.as_list().unwrap().items {
                let nm = d(dd, "debugName").and_then(Node::as_str).unwrap_or("");
                if by_name.contains_key(nm) && !seen.contains(nm) {
                    seen.insert(nm.to_owned());
                    first.push(by_name[nm]);
                    if !name_of(props).ends_with("_f_w") {
                        last_every = first.len() as i64;
                    }
                }
            }
        }
    }
    let stock: Vec<usize> = (0..kids.len()).filter(|i| !name_of(&kids[*i]).starts_with("rd_")).collect();
    let rest: Vec<usize> = (0..kids.len()).filter(|i| name_of(&kids[*i]).starts_with("rd_") && !seen.contains(name_of(&kids[*i]))).collect();
    let order: Vec<Node> = stock.iter().chain(&first).chain(&rest).map(|i| kids[*i].clone()).collect();
    let ns = stock.len() as i64;
    let nf = first.len() as i64;
    lcd.scene_mut().as_dict_mut().unwrap().set("children", lst(order));
    (ns + last_every - 1, ns + nf - 1)
}

// 2.3.20: the game keeps a node's child count in one byte and walks the screen with a 256-entry stack, all of a node's
// children at once; a nested node's elementId is the hash of its dotted path, but a widget names it by its own name
// alone (2.3.22). See build_ui.py group_nodes.
const GROUP_SIZE: usize = 64;
const WALK_STACK_MAX: usize = 224; // of the game's 256

fn kids_of(n: &Node) -> &[Node] {
    d(n, "children").and_then(Node::as_list).map(|l| l.items.as_slice()).unwrap_or(&[])
}

/// The most entries the game's walk of the screen has on its stack at once (build_ui.walk_stack).
fn walk_stack(root: &Node) -> usize {
    let (mut stack, mut most, mut n): (Vec<Option<&Node>>, usize, Option<&Node>) = (Vec::new(), 0, Some(root));
    loop {
        let kids = n.map(kids_of).unwrap_or(&[]);
        if !kids.is_empty() {
            stack.push(None);
            stack.extend(kids[1..].iter().rev().map(Some));
            most = most.max(stack.len());
            n = Some(&kids[0]);
        } else if let Some(x) = stack.pop() {
            n = x;
        } else {
            return most;
        }
    }
}

/// The top-level nodes without a colour under groups of GROUP_SIZE, their ids with them (build_ui.group_nodes).
/// Returns the report line.
pub fn group_nodes(lcd: &mut Layout, tpl: &Template, rng: &mut PyRandom) -> Result<String, String> {
    let mut col: HashSet<String> = HashSet::new();
    for w in tpl.widgets().items.iter().filter(|w| coloured(w)) {
        for path in &w.as_list().unwrap().items[4].as_list().ok_or("no node paths")?.items {
            for dd in &path.as_list().ok_or("no node path")?.items {
                col.insert(d(dd, "debugName").and_then(Node::as_str).unwrap_or("").to_owned());
            }
        }
    }
    enum Slot {
        One(Node),
        Run(usize),
    }
    let kids = std::mem::take(&mut lcd.children_mut().items);
    let (mut runs, mut order, mut was): (Vec<Vec<Node>>, Vec<Slot>, bool) = (Vec::new(), Vec::new(), false);
    for k in kids {
        if !name_of(&k).starts_with("rd_") || col.contains(name_of(&k)) || !kids_of(&k).is_empty() {
            order.push(Slot::One(k));
            was = false;
            continue;
        }
        if !was || runs.last().is_none_or(|r| r.len() >= GROUP_SIZE) {
            runs.push(Vec::new());
            order.push(Slot::Run(runs.len() - 1));
            was = true;
        }
        runs.last_mut().unwrap().push(k);
    }
    // the empty nodes, copied from a stock one: the stock nodes back in for it
    let like = order.iter().find_map(|s| match s {
        Slot::One(n) if name_of(n) == "ers_null" => Some(n.clone()),
        _ => None,
    }).ok_or("no ers_null to copy a group from")?;
    lcd.children_mut().items.push(like);
    for i in 0..runs.len() {
        lcd.add_null(&format!("rd_g{i:02}"), rng)?;
    }
    let mut groups: Vec<Option<Node>> = lcd.children_mut().items.drain(..).skip(1).map(Some).collect();
    for (i, run) in runs.into_iter().enumerate() {
        let g = format!("rd_g{i:02}");
        let list = groups[i].as_mut().unwrap().as_dict_mut().unwrap().get_mut("children").and_then(Node::as_list_mut).ok_or("no children")?;
        for mut k in run {
            let nm = name_of(&k).to_owned();
            k.as_dict_mut().unwrap().set("elementId", Node::U32(djb2(&format!("{g}.{nm}"))));
            list.items.push(k);
        }
    }
    let (n_groups, n_top) = (groups.len(), order.len());
    lcd.children_mut().items = order.into_iter().map(|s| match s {
        Slot::One(n) => n,
        Slot::Run(i) => groups[i].take().unwrap(),
    }).collect();
    let most = lcd.nodes().iter().map(|n| kids_of(n).len()).max().unwrap_or(0);
    let stack = walk_stack(lcd.scene());
    if most > 255 || stack > WALK_STACK_MAX {
        return Err(format!("the screen tree is too wide for the game: {most} children, walk stack {stack}"));
    }
    Ok(format!("node groups: {n_groups}, top level {n_top}, most children {most} of 255, walk stack {stack} of 256"))
}

/// Every nodeId a tree names, with its debugName.
fn node_ids(x: &Node, out: &mut HashMap<u32, String>) {
    match x {
        Node::Dict(dd) => {
            if let Some(Node::U32(v)) = dd.get("nodeId") {
                out.insert(*v, dd.get("debugName").and_then(Node::as_str).unwrap_or("?").to_owned());
            }
            for (_, v) in &dd.items {
                if matches!(v, Node::Dict(_) | Node::List(_)) {
                    node_ids(v, out);
                }
            }
        }
        Node::List(l) => {
            for v in &l.items {
                if matches!(v, Node::Dict(_) | Node::List(_)) {
                    node_ids(v, out);
                }
            }
        }
        _ => {}
    }
}

/// The wheel screen's top elements other templates of the archives name (shared_stock_elements). `uidf` is every
/// UIDF resource of the dash's archives as (resource name, data); the dash's own lcd_modern template is skipped.
pub fn shared_stock_elements(lcd: &Layout, uidf: &[(String, Vec<u8>)], tpl_name: &str) -> Result<HashSet<String>, String> {
    let mut owner: HashMap<u32, String> = HashMap::new();
    for k in &lcd.scene().as_dict().unwrap().get("children").and_then(Node::as_list).unwrap().items {
        let mut v = Vec::new();
        walk_nodes(k, &mut v);
        for n in v {
            owner.insert(djb2(name_of(n)), name_of(k).to_owned());
        }
    }
    let mut keep = HashSet::new();
    for (name, data) in uidf {
        let root = pkg::read(data)?;
        let Some(Node::List(ts)) = d(&root, "Templates") else { continue };
        for t in &ts.items {
            let tname = t.as_list().and_then(|l| d(&l.items[0], "name")).and_then(Node::as_str).unwrap_or("");
            if name == tpl_name && tname == "lcd_modern" {
                continue;
            }
            let mut ids = HashMap::new();
            node_ids(t, &mut ids);
            for id in ids.keys() {
                if let Some(o) = owner.get(id) {
                    keep.insert(o.clone());
                }
            }
        }
    }
    Ok(keep)
}

/// The launcher's rule (archive_check): every node a template names that a scene of its archive had must still be in
/// some scene's nodeidlookup. `archives`: each archive's resources as (name, type, data). Returns the problems.
pub fn archive_check(lcd_data: &[u8], tpl_data: &[u8], archives: &[(String, Vec<(String, String, Vec<u8>)>)],
                     lcd_name: &str, tpl_name: &str) -> Vec<String> {
    let lookup = |data: &[u8]| -> HashSet<u32> {
        let Ok(root) = pkg::read(data) else { return HashSet::new() };
        let mut out = HashSet::new();
        if let Some(Node::List(sl)) = d(&root, "scenelist") {
            for sc in &sl.items {
                if let Some(Node::List(l)) = d(sc, "nodeidlookup") {
                    out.extend(l.items.iter().filter_map(|x| if let Node::U32(v) = x { Some(*v) } else { None }));
                }
            }
        }
        out
    };
    let ours = lookup(lcd_data);
    let mut problems = Vec::new();
    for (pkg_name, res) in archives {
        let (mut before, mut after, mut templates) = (HashSet::new(), HashSet::new(), Vec::new());
        for (name, t, data) in res {
            if t == "UILayout" {
                let ids = lookup(data);
                before.extend(ids.iter().copied());
                after.extend(if name == lcd_name { ours.iter().copied().collect::<Vec<_>>() } else { ids.into_iter().collect() });
            } else if t == "UIDF" {
                templates.push((name.clone(), if name == tpl_name { tpl_data.to_vec() } else { data.clone() }));
            }
        }
        for (name, data) in templates {
            let mut refs = HashMap::new();
            if let Ok(root) = pkg::read(&data) {
                node_ids(&root, &mut refs);
            }
            let lost: BTreeSet<&String> = refs.iter().filter(|(i, _)| before.contains(*i) && !after.contains(*i)).map(|(_, n)| n).collect();
            if !lost.is_empty() {
                let short = |p: &str| p.rsplit('/').next().unwrap_or(p).to_owned();
                problems.push(format!("{}: {} names {}, which no scene of its archive has any more", short(pkg_name), short(&name),
                                      lost.into_iter().cloned().collect::<Vec<_>>().join(", ")));
            }
        }
    }
    problems
}
