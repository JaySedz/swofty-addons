//! The launcher side: the Swofty launcher runs this helper and talks to it in JSON lines (hello / view / event /
//! tick / build), as with Immersive Pitstops' and AI Helmets' helpers.
//!
//! 2.0.6: the "Driver Display" page, three tabs:
//!   Screen       the screen the game loads (a dropdown with each screen's race page picture), and its picture.
//!   Dash Editor  opens the Dash Editor (bin/dd-editor.exe, its own window); the screens saved there are listed here
//!                and in the Screen dropdown (Use, Edit, Delete; Import layout for a file someone shared).
//!   Settings     what the addon settings list held up to 2.0.5.
//!
//! data_dir/config.json holds the page ({"screen", "settings"}); the build copies it into the game folder for the
//! plugin (native/src/page_config.hpp), and each change is also written there at once. data_dir/layouts/ holds the
//! editor's screens (<id>.json, the dd-layout-1 layout; <id>.png, its race page picture).
//!
//! At Play the chosen screen's archive edits go back to the launcher: a released screen's from the addon's own
//! erp/driver_display.json (sources in the addon folder), a Dash Editor screen built here (sources in cache_dir).

use crate::build::{self, GameFiles, PKGS};
use crate::convert;
use crate::text::TextDraw;
use crate::texture;
use serde_json::{Value, json};
use std::io::{BufRead, Lines, StdinLock, StdoutLock, Write};
use std::path::{Path, PathBuf};

const API: u64 = 1;
const SECTION: &str = "dd";
pub const SID: &str = "custom";
const TPS_TAG: &str = "rd_tps_cust";
const GAME_DIR: &str = "swofty/addons/sedz.driver-display/";
const DEFAULT_SCREEN: &str = "classic";
// 2.3.8: the Linux helper's page without a Linux Dash Editor in bin/
const NO_LINUX_EDITOR: &str = "The Dash Editor isn't available on Linux yet. The ready-made screens and the settings work, \
and a screen someone shares from the Dash Editor can still be imported here with Import layout.";

struct Host {
    lines: Lines<StdinLock<'static>>,
    out: StdoutLock<'static>,
    next: u64,
}

impl Host {
    fn send(&mut self, m: &Value) {
        writeln!(self.out, "{m}").and_then(|()| self.out.flush()).ok();
    }

    fn call(&mut self, method: &str, params: Value) -> Result<Value, String> {
        let id = self.next;
        self.next += 1;
        self.send(&json!({ "id": id, "method": method, "params": params }));
        let line = self.lines.next().ok_or("the launcher closed the connection")?.map_err(|e| e.to_string())?;
        let reply: Value = serde_json::from_str(&line).map_err(|e| format!("bad reply to {method}: {e}"))?;
        if reply["id"] != json!(id) {
            return Err(format!("the launcher answered {method} out of order"));
        }
        if let Some(e) = reply.get("error") {
            return Err(e.as_str().unwrap_or("error").to_owned());
        }
        Ok(reply["result"].clone())
    }

    fn progress(&mut self, done: f32, text: &str) {
        self.send(&json!({ "method": "progress", "params": { "done": done, "text": text } }));
    }

    fn invalidate(&mut self) {
        self.send(&json!({ "method": "invalidate", "params": { "section": SECTION } }));
    }
}

/// The Settings tab's values in config.json "settings", with their defaults (the addon settings' up to 2.0.5).
fn settings_defaults() -> Vec<(&'static str, Value)> {
    vec![
        ("page_action", json!(1)),
        ("delta_ref", json!("previous")),
        ("start_lights", json!(true)),
        ("shift_lights", json!("all")),
        ("side_lights", json!("blue")),
        ("radio_tags", json!(true)),
        ("undercut", json!(true)),
        ("pace_targets", json!(true)),
        // 2.3.1: each pop-up and alert on its own switch (Popups)
        ("pop_formation", json!(true)),
        ("pop_red", json!(true)),
        ("pop_sc", json!(true)),
        ("pop_slow", json!(true)),
        ("pop_yellow", json!(true)),
        ("pop_blue", json!(true)),
        ("pop_green", json!(true)),
        ("pop_limiter", json!(true)),
        ("pop_penalties", json!(true)),
        ("pop_warnings", json!(true)),
        ("pop_invalid", json!(true)),
        ("pop_overtake", json!(true)),
        ("pop_settings", json!(true)),
        ("pop_final", json!(true)),
        ("pop_chequered", json!(true)),
        ("pop_dnf", json!(true)),
        ("pop_pitstop", json!(true)),
        ("pop_turbo", json!(true)),
        ("pop_fastest", json!(true)),
        ("pop_retired", json!(true)),
        ("pop_contact", json!(true)),
        ("pop_backmarker", json!(true)),
        ("pop_pitwindow", json!(true)),
        ("pop_rain", json!(true)),
        ("pop_damage", json!(true)),
        ("pop_tyrewear", json!(true)),
        ("pop_puncture", json!(true)),
        ("pop_sectors", json!(true)),
        ("pop_ers", json!(false)), // 2.3.2: off by default
        ("wear_amber", json!(40)),
        ("wear_red", json!(70)),
        ("ferrari_screen", json!(true)),
        ("verbose", json!(false)),
    ]
}

/// A screen of the dropdown.
struct ScreenItem {
    value: String,
    label: String,
    group: &'static str,
    preview: Option<PathBuf>,
}

/// A Dash Editor screen in data_dir/layouts.
struct Saved {
    id: String,
    name: String,
    elements: usize,
    saved: String,
    preview: Option<PathBuf>,
}

struct App {
    data_dir: PathBuf,
    cache_dir: PathBuf,
    addon_dir: PathBuf,
    vanilla: bool,
    tab: String,
    seen: String,
    editor: Option<std::process::Child>,
}

fn text_line(t: &str, tone: &str) -> Value {
    json!({ "text": { "text": t, "tone": tone } })
}

fn rd(p: &Path) -> Result<Vec<u8>, String> {
    std::fs::read(p).map_err(|e| format!("{}: {e}", p.display()))
}

fn mtime(p: &Path) -> u64 {
    std::fs::metadata(p).and_then(|m| m.modified()).ok().and_then(|t| t.duration_since(std::time::UNIX_EPOCH).ok()).map(|d| d.as_secs()).unwrap_or(0)
}

fn is_on(v: &Value) -> bool {
    v != &json!(false) && v != &json!("off")
}

impl App {
    fn layouts_dir(&self) -> PathBuf {
        self.data_dir.join("layouts")
    }

    fn config(&self) -> Value {
        let mut c: Value = std::fs::read(self.data_dir.join("config.json")).ok().and_then(|b| serde_json::from_slice(&b).ok()).unwrap_or(json!({}));
        if !c.is_object() {
            c = json!({});
        }
        if !c["screen"].is_string() {
            c["screen"] = json!(DEFAULT_SCREEN);
        }
        if !c["settings"].is_object() {
            c["settings"] = json!({});
        }
        for (k, v) in settings_defaults() {
            if c["settings"].get(k).is_none() {
                c["settings"][k] = v;
            }
        }
        c
    }

    /// data_dir's copy, and the game folder's copy at once so a running game reads it within 2 s (not at a build:
    /// the build's file.put hands it over then).
    fn save(&self, host: Option<&mut Host>, c: &Value) -> Result<(), String> {
        let text = serde_json::to_string_pretty(c).map_err(|e| e.to_string())?;
        std::fs::create_dir_all(&self.data_dir).ok();
        std::fs::write(self.data_dir.join("config.json"), &text).map_err(|e| format!("config.json: {e}"))?;
        if let Some(host) = host {
            if let Ok(Value::String(dir)) = host.call("addon_game_dir", Value::Null) {
                if Path::new(&dir).is_dir() {
                    std::fs::write(Path::new(&dir).join("config.json"), &text).ok();
                }
            }
        }
        Ok(())
    }

    /// A picture shown on the page, copied into cache_dir under a name that changes with it (the launcher keeps a
    /// picture by its path).
    fn shown(&self, src: &Path, key: &str) -> Option<PathBuf> {
        let meta = std::fs::metadata(src).ok()?;
        let dir = self.cache_dir.join("previews");
        std::fs::create_dir_all(&dir).ok()?;
        let dst = dir.join(format!("{key}-{}-{}.png", mtime(src), meta.len()));
        if !dst.exists() {
            // the older copies of this picture go
            if let Ok(list) = std::fs::read_dir(&dir) {
                for e in list.flatten() {
                    if e.file_name().to_string_lossy().starts_with(&format!("{key}-")) {
                        std::fs::remove_file(e.path()).ok();
                    }
                }
            }
            std::fs::copy(src, &dst).ok()?;
        }
        Some(dst)
    }

    fn saved(&self) -> Vec<Saved> {
        let mut out = Vec::new();
        let Ok(list) = std::fs::read_dir(self.layouts_dir()) else { return out };
        let files: Vec<PathBuf> = list.flatten().map(|e| e.path()).filter(|p| p.extension().is_some_and(|x| x == "json")).collect();
        for p in files {
            let id = p.file_stem().and_then(|s| s.to_str()).unwrap_or("").to_owned();
            let Some(lay) = std::fs::read(&p).ok().and_then(|b| serde_json::from_slice::<Value>(&b).ok()) else { continue };
            let name = lay["name"].as_str().filter(|s| !s.trim().is_empty()).map(str::to_owned).unwrap_or_else(|| id.clone());
            let png = p.with_extension("png");
            out.push(Saved {
                elements: lay["elements"].as_array().map(Vec::len).unwrap_or(0),
                saved: civil(mtime(&p)),
                preview: if png.exists() { self.shown(&png, &format!("l_{id}")) } else { None },
                name,
                id,
            });
        }
        out.sort_by_key(|s| s.name.to_lowercase());
        out
    }

    fn screens(&self, saved: &[Saved]) -> Vec<ScreenItem> {
        let mut out = Vec::new();
        let list: Value = std::fs::read(self.addon_dir.join("ui").join("screens.json")).ok().and_then(|b| serde_json::from_slice(&b).ok()).unwrap_or(json!({}));
        for s in list["screens"].as_array().into_iter().flatten() {
            let id = s["id"].as_str().unwrap_or("").to_owned();
            let preview = s["preview"].as_str().and_then(|p| self.shown(&self.addon_dir.join(p), &format!("s_{id}")));
            out.push(ScreenItem {
                label: s["label"].as_str().unwrap_or(&id).to_owned(),
                group: if s["test"] == true { "Test screens" } else { "Driver Display screens" },
                value: id,
                preview,
            });
        }
        // the released screens first, the test ones after them, then yours
        out.sort_by_key(|s| s.group != "Driver Display screens");
        for l in saved {
            out.push(ScreenItem { value: format!("custom:{}", l.id), label: l.name.clone(), group: "Your screens", preview: l.preview.clone() });
        }
        out
    }

    /// What changes the page: the layouts folder's files (the editor saves there) and whether the editor is open.
    fn signature(&mut self) -> String {
        let mut s = String::new();
        if let Ok(list) = std::fs::read_dir(self.layouts_dir()) {
            let mut v: Vec<String> = list.flatten().map(|e| format!("{}:{}:{}", e.file_name().to_string_lossy(), mtime(&e.path()), e.metadata().map(|m| m.len()).unwrap_or(0))).collect();
            v.sort();
            s = v.join("|");
        }
        format!("{s}#{}", self.editor_open())
    }

    fn editor_open(&mut self) -> bool {
        match &mut self.editor {
            Some(c) => match c.try_wait() {
                Ok(None) => true,
                _ => {
                    self.editor = None;
                    false
                }
            },
            None => false,
        }
    }

    fn view(&mut self) -> Result<Value, String> {
        self.seen = self.signature();
        let cfg = self.config();
        let saved = self.saved();
        let screens = self.screens(&saved);
        let current = cfg["screen"].as_str().unwrap_or(DEFAULT_SCREEN).to_owned();
        let mut editor_tab = json!({ "id": "editor", "label": "Dash Editor", "icon": "pencil" });
        if !saved.is_empty() {
            editor_tab["badge"] = json!(saved.len().to_string());
        }
        let mut blocks = vec![json!({ "tabs": {
            "id": "page",
            "items": [ { "id": "screen", "label": "Screen", "icon": "gauge" }, editor_tab, { "id": "settings", "label": "Settings", "icon": "settings" }, { "id": "setup", "label": "Setup Instructions", "icon": "info" } ],
            "active": self.tab
        }})];
        let subtitle = match self.tab.as_str() {
            "editor" => {
                blocks.extend(self.editor_tab(&saved, &current));
                "Design your own wheel screen"
            }
            "setup" => {
                blocks.extend(self.setup_tab());
                "The steps to get Driver Display working, in order"
            }
            "settings" => {
                blocks.extend(settings_tab(&cfg["settings"]));
                "What the display shows, and how"
            }
            _ => {
                blocks.extend(screen_tab(&screens, &current));
                "The screen every car's wheel shows"
            }
        };
        let mut page = json!({
            "subtitle": subtitle,
            "tick": true,
            "body": { "blocks": blocks },
            "footer": "The screen is installed at the next launch. The settings also reach a game that's running."
        });
        let mut notices = Vec::new();
        if self.vanilla {
            notices.push(json!({ "text": "The vanilla profile takes no addons, so it keeps the game's wheel screen.", "tone": "warn" }));
        }
        if self.tab == "editor" && !cfg!(windows) && !self.editor_exe().exists() {
            notices.push(json!({ "text": NO_LINUX_EDITOR, "tone": "info" }));
        }
        let last: Value = std::fs::read(self.cache_dir.join("last_build.json")).ok().and_then(|b| serde_json::from_slice(&b).ok()).unwrap_or(Value::Null);
        if let Some(err) = last["error"].as_str() {
            notices.push(json!({ "text": format!("Your screen couldn't be built at the last launch, so Classic was used: {err}"), "tone": "warn" }));
        }
        if !notices.is_empty() {
            page["notices"] = json!(notices);
        }
        Ok(page)
    }

    /// 2.2.4: the Setup Instructions tab (the user's own steps and screenshots: ui/setup/step_<n>.png)
    fn setup_tab(&self) -> Vec<Value> {
        let mut blocks = vec![json!({ "label": "SETUP INSTRUCTIONS" })];
        for (n, (title, lines, pics)) in SETUP_STEPS.iter().enumerate() {
            let mut inner: Vec<Value> = lines.iter().map(|t| json!({ "text": { "text": t } })).collect();
            for &(pic, w, h) in pics.iter() {
                let src = self.addon_dir.join("ui").join("setup").join(format!("step_{pic}.png"));
                if let Some(p) = self.shown(&src, &format!("setup_{pic}")) {
                    inner.push(json!({ "image": { "path": p.to_string_lossy(), "width": w, "height": h, "fit": "contain", "transparent": true } }));
                }
            }
            blocks.push(json!({ "card": { "title": format!("{}. {title}", n + 1), "blocks": inner } }));
        }
        blocks
    }

    fn editor_tab(&mut self, saved: &[Saved], current: &str) -> Vec<Value> {
        let open = self.editor_open();
        let mut blocks = vec![json!({ "drop_zone": {
            "icon": "pencil",
            "title": if open { "The Dash Editor is open" } else { "Dash Editor" },
            "text": "Lay out your own wheel screen: drag values, boxes, bars and labels onto the screen, page by page. The screens you save appear here and in the Screen tab.",
            "button": { "id": "open_editor", "label": if open { "Show the Dash Editor" } else { "Open the Dash Editor" }, "icon": "pencil", "style": "primary", "size": "large" }
        }})];
        let mut cards = Vec::new();
        for l in saved {
            let value = format!("custom:{}", l.id);
            let in_use = value == current;
            let mut inner = Vec::new();
            if let Some(p) = &l.preview {
                inner.push(json!({ "image": { "path": p.to_string_lossy(), "width": 480, "height": 288, "fit": "contain" } }));
            }
            inner.push(json!({ "facts": [ { "label": "Elements", "value": l.elements.to_string() }, { "label": "Saved", "value": l.saved } ] }));
            let mut buttons = Vec::new();
            if !in_use {
                buttons.push(json!({ "id": format!("use:{}", l.id), "label": "Use this screen", "icon": "circle-check", "style": "primary" }));
            }
            buttons.push(json!({ "id": format!("edit:{}", l.id), "label": "Edit", "icon": "pencil" }));
            buttons.push(json!({ "id": format!("del:{}", l.id), "label": "Delete", "icon": "trash", "style": "ghost",
                "kind": { "confirm": { "title": format!("Delete {}?", l.name), "text": "The screen is removed from the Dash Editor and the Screen list. This can't be undone." } } }));
            inner.push(json!({ "buttons": buttons }));
            let pills = if in_use { json!([{ "text": "In use", "tone": "accent", "dot": true }]) } else { json!([]) };
            cards.push(json!({ "card": { "title": l.name, "subtitle": if in_use { "Shown in the game" } else { "Your screen" }, "pills": pills, "blocks": inner } }));
        }
        blocks.push(json!({ "label": "YOUR SCREENS" }));
        if cards.is_empty() {
            blocks.push(text_line("None yet. The screens you save in the Dash Editor appear here.", "muted"));
        } else {
            blocks.push(json!({ "grid": { "columns": 2, "blocks": cards } }));
        }
        blocks.push(json!({ "buttons": [
            { "id": "import", "label": "Import a layout file…", "icon": "upload",
              "kind": { "pick": { "title": "Choose a Dash Editor layout", "extensions": ["json"], "folders": false, "multiple": true } } },
            { "id": "folder", "label": "Open the screens folder", "icon": "folder-open", "style": "ghost" }
        ]}));
        blocks
    }

    /// 2.3.10: the game's wheel font (Formula1-TV-600 Bold) from the player's own install, kept in the cache folder
    /// (gamefont.rs). Never shipped: every player's helper takes it from their game. None when it can't be read: the
    /// build and the editor then fall back to Bahnschrift and Titillium as before.
    fn game_font(&self, host: &mut Host) -> Option<PathBuf> {
        let rel = crate::gamefont::ERP_REL;
        let mut erps: Vec<PathBuf> = Vec::new();
        if let Ok(Value::String(p)) = host.call("game_original", json!({ "rel": rel })) {
            erps.push(PathBuf::from(p));
        }
        if let Ok(Value::String(d)) = host.call("game_dir", Value::Null) {
            erps.push(PathBuf::from(d).join(rel));
        }
        let mut why = String::from("no game folder from the launcher");
        for erp in erps.iter().filter(|p| p.is_file()) {
            match crate::gamefont::cached(erp, &self.cache_dir) {
                Ok(p) => return Some(p),
                Err(e) => why = e,
            }
        }
        eprintln!("[driver-display] the game's wheel font couldn't be read ({why}): using the stand-in fonts");
        None
    }

    /// 2.3.8: bin/dd-editor.exe on Windows, bin/dd-editor on Linux
    fn editor_exe(&self) -> PathBuf {
        self.addon_dir.join("bin").join(if cfg!(windows) { "dd-editor.exe" } else { "dd-editor" })
    }

    fn launch_editor(&mut self, host: &mut Host, open: Option<&str>) -> Result<Value, String> {
        std::fs::create_dir_all(self.layouts_dir()).map_err(|e| e.to_string())?;
        if self.editor_open() {
            // the open editor watches this file: it comes to the front and opens that screen
            let req = json!({ "open": open, "at": now_ms() });
            std::fs::write(self.layouts_dir().join(".request"), req.to_string()).ok();
            return Ok(json!("none"));
        }
        let exe = self.editor_exe();
        if !exe.exists() {
            if !cfg!(windows) {
                return Err(NO_LINUX_EDITOR.into());
            }
            return Err(format!("the Dash Editor is missing ({}): reinstall Driver Display", exe.display()));
        }
        // 2.3.8: an unpacked package's files aren't executable on Linux (the launcher sets it on the helper only)
        #[cfg(unix)]
        {
            use std::os::unix::fs::PermissionsExt;
            if let Ok(m) = std::fs::metadata(&exe) {
                if m.permissions().mode() & 0o111 == 0 {
                    let mut p = m.permissions();
                    p.set_mode(p.mode() | 0o755);
                    std::fs::set_permissions(&exe, p).ok();
                }
            }
        }
        let mut cmd = std::process::Command::new(&exe);
        cmd.arg("--layouts").arg(self.layouts_dir()).arg("--cache").arg(self.cache_dir.join("editor"));
        if let Some(id) = open {
            cmd.arg("--open").arg(id);
        }
        // 2.3.10: the editor draws in the game's own font (it shows exactly what the wheel will)
        if let Some(f) = self.game_font(host) {
            cmd.arg("--font").arg(f);
        }
        cmd.stdin(std::process::Stdio::null()).stdout(std::process::Stdio::null()).stderr(std::process::Stdio::null());
        self.editor = Some(cmd.spawn().map_err(|e| format!("could not start the Dash Editor: {e}"))?);
        Ok(json!("reload"))
    }

    fn event(&mut self, host: &mut Host, ev: &Value) -> Result<Value, String> {
        if let Some(t) = ev["tab"]["tab"].as_str() {
            self.tab = t.to_owned();
            return Ok(json!("reload"));
        }
        if let Some(sub) = ev.get("submit") {
            let mut cfg = self.config();
            let values = &sub["values"];
            match sub["form"].as_str().unwrap_or("") {
                "screen" => {
                    if let Some(s) = values["screen"].as_str() {
                        cfg["screen"] = json!(s);
                    }
                }
                f if f.starts_with("settings") => {
                    for (k, _) in settings_defaults() {
                        if let Some(v) = values.get(k) {
                            cfg["settings"][k] = v.clone();
                        }
                    }
                }
                _ => return Ok(json!("none")),
            }
            self.save(Some(host), &cfg)?;
            return Ok(json!("reload"));
        }
        if let Some(pk) = ev.get("picked").filter(|p| p["id"] == "import") {
            let mut added = Vec::new();
            for p in pk["paths"].as_array().into_iter().flatten().filter_map(Value::as_str) {
                let raw = std::fs::read(p).map_err(|e| format!("{p}: {e}"))?;
                let mut lay: Value = serde_json::from_slice(&raw).map_err(|_| format!("{}: not a layout file (it isn't JSON)", file_name(p)))?;
                // checked by converting it: a file the build can't use is refused here, not at Play
                convert::convert(&lay, SID, "Custom").map_err(|e| format!("{}: {e}", file_name(p)))?;
                if lay["name"].as_str().is_none_or(|s| s.trim().is_empty()) {
                    lay["name"] = json!(Path::new(p).file_stem().and_then(|s| s.to_str()).unwrap_or("Layout").replace(['-', '_'], " "));
                }
                let id = new_id(added.len());
                std::fs::create_dir_all(self.layouts_dir()).map_err(|e| e.to_string())?;
                std::fs::write(self.layouts_dir().join(format!("{id}.json")), serde_json::to_vec_pretty(&lay).unwrap()).map_err(|e| e.to_string())?;
                added.push(lay["name"].as_str().unwrap_or("").to_owned());
            }
            let tail = if self.editor_exe().exists() { "Open it in the Dash Editor and save it to give it a picture." } else { "It's ready to use (without a picture here)." };
            return Ok(json!({ "notice": format!("Imported {}. {tail}", added.join(", ")) }));
        }
        let Some(id) = ev["click"]["id"].as_str() else { return Ok(json!("none")) };
        if id == "open_editor" {
            return self.launch_editor(host, None);
        }
        if id == "folder" {
            std::fs::create_dir_all(self.layouts_dir()).ok();
            return Ok(json!({ "open": self.layouts_dir() }));
        }
        if let Some(l) = id.strip_prefix("edit:") {
            return self.launch_editor(host, Some(l));
        }
        let mut cfg = self.config();
        if let Some(l) = id.strip_prefix("use:") {
            cfg["screen"] = json!(format!("custom:{l}"));
        } else if let Some(l) = id.strip_prefix("del:") {
            for ext in ["json", "png"] {
                std::fs::remove_file(self.layouts_dir().join(format!("{l}.{ext}"))).ok();
            }
            if cfg["screen"] == json!(format!("custom:{l}")) {
                cfg["screen"] = json!(DEFAULT_SCREEN);
            }
        } else {
            return Ok(json!("none"));
        }
        self.save(Some(host), &cfg)?;
        Ok(json!("reload"))
    }

    fn tick(&mut self, host: &mut Host) {
        if self.signature() != self.seen {
            host.invalidate();
        }
    }

    /// At Play: the chosen screen's edits and the page's config.json for the plugin.
    fn build(&mut self, host: &mut Host, params: &Value) -> Result<Value, String> {
        let cfg = self.config();
        self.save(None, &cfg)?;
        let mut ops = vec![json!({ "op": "file.put", "source": { "root": "data", "path": "config.json" }, "target": format!("{GAME_DIR}config.json") })];
        let mut lines = Vec::new();
        let mut warnings = Vec::new();
        let stable: Vec<&str> = params["features"]["stable"].as_array().into_iter().flatten().filter_map(Value::as_str).collect();
        if !stable.is_empty() && !stable.contains(&"erp") {
            warnings.push("this game loader can't apply archive changes, so the wheel screen isn't installed".to_owned());
            return Ok(json!({ "ops": ops, "lines": lines, "warnings": warnings }));
        }
        let mut screen = cfg["screen"].as_str().unwrap_or(DEFAULT_SCREEN).to_owned();
        let mut last = json!({});
        if let Some(id) = screen.strip_prefix("custom:").map(str::to_owned) {
            match self.build_custom(host, &id) {
                Ok((l, o)) => {
                    lines.extend(l.clone());
                    ops.extend(o);
                    last = json!({ "lines": l });
                }
                Err(e) => {
                    warnings.push(format!("your screen couldn't be built ({e}); the {DEFAULT_SCREEN} screen is used"));
                    last = json!({ "error": e });
                    screen = DEFAULT_SCREEN.to_owned();
                }
            }
        }
        let fix = is_on(&cfg["settings"]["ferrari_screen"]);
        let all: Value = serde_json::from_slice(&rd(&self.addon_dir.join("erp").join("driver_display.json"))?).map_err(|e| e.to_string())?;
        let known = all["ops"].as_array().into_iter().flatten().any(|o| o["when"]["screen"].as_str() == Some(screen.as_str()));
        if !screen.starts_with("custom:") && !known {
            warnings.push(format!("the screen {screen} isn't in this version; the {DEFAULT_SCREEN} screen is used"));
            screen = DEFAULT_SCREEN.to_owned();
        }
        let mut n = 0;
        for op in all["ops"].as_array().into_iter().flatten() {
            let when = &op["when"];
            let take = if when.get("ferrari_screen").is_some() { fix } else { when["screen"].as_str() == Some(screen.as_str()) };
            if !take {
                continue;
            }
            let mut o = op.clone();
            o.as_object_mut().unwrap().remove("when");
            o["op"] = json!(format!("erp.{}", op["op"].as_str().unwrap_or("")));
            ops.push(o);
            n += 1;
        }
        if !screen.starts_with("custom:") {
            lines.push(format!("screen {screen}: {n} archive edit(s)"));
        }
        // 2.3.1: Spool Up's CHARGE TURBO / TURBO FULL screens off: the screen's template with their switches renamed to
        // ones nothing sets (the same length, so nothing else in the file moves)
        if !is_on(&cfg["settings"]["pop_turbo"]) {
            let mut k = 0;
            for o in ops.iter_mut() {
                if o["resource"].as_str() != Some("eaid://ui_package/templates/race_assets_f1.ui") {
                    continue;
                }
                let from = match &o["source"] {
                    Value::String(p) => self.addon_dir.join(p),
                    v if v["root"] == "cache" => self.cache_dir.join(v["path"].as_str().unwrap_or("")),
                    _ => continue,
                };
                let mut b = rd(&from)?;
                let (find, put) = (b"#view_model_data.hud_spool_", b"#view_model_data.dd_spoff__");
                let mut hits = 0;
                let mut i = 0;
                while i + find.len() <= b.len() {
                    if &b[i..i + find.len()] == find {
                        b[i..i + find.len()].copy_from_slice(put);
                        hits += 1;
                        i += find.len();
                    } else {
                        i += 1;
                    }
                }
                if hits == 0 {
                    continue;
                }
                let rel = format!("spool_off/race_assets_f1_{k}.ui");
                std::fs::create_dir_all(self.cache_dir.join("spool_off")).ok();
                std::fs::write(self.cache_dir.join(&rel), &b).map_err(|e| format!("{rel}: {e}"))?;
                o["source"] = json!({ "root": "cache", "path": rel });
                k += 1;
            }
            lines.push(format!("Spool Up's turbo screens off ({k} template(s))"));
        }
        lines.push(format!("Ferrari wheel screen fix {}", if fix { "on" } else { "off" }));
        std::fs::create_dir_all(&self.cache_dir).ok();
        std::fs::write(self.cache_dir.join("last_build.json"), last.to_string()).ok();
        Ok(json!({ "ops": ops, "lines": lines, "warnings": warnings }))
    }

    fn build_custom(&self, host: &mut Host, id: &str) -> Result<(Vec<String>, Vec<Value>), String> {
        let lay: Value = serde_json::from_slice(&std::fs::read(self.layouts_dir().join(format!("{id}.json"))).map_err(|_| "it was deleted".to_owned())?)
            .map_err(|e| e.to_string())?;
        let name = lay["name"].as_str().unwrap_or(id).to_owned();
        host.progress(0.05, "Converting your screen");
        // 2.3.10: the game's own font, when it can be read: its widths for fitting, its letters for the label pictures
        let game_font = self.game_font(host);
        let mut text = match game_font.as_deref().map(TextDraw::game) {
            Some(Ok(t)) => {
                if let Some(m) = std::fs::read(game_font.as_deref().unwrap()).ok().and_then(|d| ab_glyph::FontVec::try_from_vec(d).ok()).as_ref().and_then(crate::gamefont::metrics) {
                    convert::use_game_widths(m.widths);
                }
                t
            }
            _ => TextDraw::bahnschrift()?,
        };
        let screen = convert::convert(&lay, SID, &name)?;
        host.progress(0.15, "Reading the game's wheel screen");
        let mut original = |rel: &str| -> Result<PathBuf, String> {
            let p = host.call("game_original", json!({ "rel": rel }))?;
            p.as_str().map(PathBuf::from).ok_or_else(|| format!("the launcher has no clean copy of {rel}"))
        };
        let game = GameFiles::from_originals(&mut original)?;
        host.progress(0.4, "Building your screen");
        let pics = screen.pictures;
        let pic = |n: &str| pics.iter().find(|(k, _)| k == n).map(|(_, g)| g.clone()).ok_or(format!("no page picture {n}"));
        let outp = format!("ui/{SID}");
        let built = build::build(&game, &screen.spec, &pic, SID, &outp, &mut text)?;
        host.progress(0.85, "Writing your screen");
        // the files: ui/custom/... in the build, custom/... in the cache folder
        let dir = self.cache_dir.join(SID);
        if dir.exists() {
            std::fs::remove_dir_all(&dir).ok();
        }
        std::fs::create_dir_all(dir.join("tex")).map_err(|e| e.to_string())?;
        let cache_rel = |rel: &str| rel.strip_prefix("ui/").unwrap_or(rel).to_owned();
        std::fs::write(dir.join("lcd_display.idf"), &built.lcd).map_err(|e| e.to_string())?;
        std::fs::write(dir.join("race_assets_f1.ui"), &built.tpl).map_err(|e| e.to_string())?;
        for (rel, data) in &built.files {
            let path = self.cache_dir.join(cache_rel(rel));
            if let Some(dir) = path.parent() {
                std::fs::create_dir_all(dir).ok(); // 2.2.6: clips/ too
            }
            std::fs::write(path, data).map_err(|e| format!("{rel}: {e}"))?;
        }
        // the shared colour switches for the plugin, in a texture of their own (a bit a pixel, never drawn)
        let mut ops = built.ops;
        let tps = tps_texture(&built.tp_shared);
        for (name, data) in [(format!("{TPS_TAG}.head"), tps.0), (format!("{TPS_TAG}.pixels"), tps.1), (format!("{TPS_TAG}.view"), tps.2)] {
            std::fs::write(dir.join("tex").join(&name), data).map_err(|e| e.to_string())?;
        }
        let view_res = format!("eaid://ui_package/art/textures/{TPS_TAG}.tif");
        for p in PKGS {
            ops.push(json!({"op": "add-resource", "erp": p, "resource": format!("{view_res}.image"), "type": "GfxSurfaceRes",
                "sources": [format!("{outp}/tex/{TPS_TAG}.head"), format!("{outp}/tex/{TPS_TAG}.pixels")]}));
            ops.push(json!({"op": "add-resource", "erp": p, "resource": view_res, "type": "GfxSRVResource",
                "sources": [format!("{outp}/tex/{TPS_TAG}.view")]}));
        }
        // the launcher's helper ops: erp.* names, sources in the cache folder
        let src = |s: &Value| json!({ "root": "cache", "path": cache_rel(s.as_str().unwrap_or("")) });
        let ops: Vec<Value> = ops.into_iter().map(|o| {
            let mut o = o;
            let op = o["op"].as_str().unwrap_or("").to_owned();
            o["op"] = json!(format!("erp.{op}"));
            if let Some(s) = o.get("source").cloned() {
                o["source"] = src(&s);
            }
            if let Some(list) = o.get("sources").and_then(Value::as_array).cloned() {
                o["sources"] = Value::Array(list.iter().map(src).collect());
            }
            o
        }).collect();
        let mut lines = vec![format!("built your screen {name}")];
        lines.extend(built.report);
        lines.extend(screen.notes);
        host.progress(1.0, "Your screen is built");
        Ok((lines, ops))
    }
}

fn screen_tab(screens: &[ScreenItem], current: &str) -> Vec<Value> {
    let mut options = Vec::new();
    let mut group = "";
    for s in screens {
        if s.group != group {
            group = s.group;
            options.push(json!({ "heading": group }));
        }
        let mut o = json!({ "value": s.value, "label": s.label });
        if let Some(p) = &s.preview {
            o["image"] = json!(p.to_string_lossy());
        }
        options.push(o);
    }
    let cur = screens.iter().find(|s| s.value == current).or_else(|| screens.iter().find(|s| s.value == DEFAULT_SCREEN));
    let mut blocks = vec![json!({ "form": { "id": "screen", "live": true, "fields": [ { "select": {
        "id": "screen", "label": "Screen", "value": cur.map(|s| s.value.as_str()).unwrap_or(DEFAULT_SCREEN),
        "help": "Every car's wheel shows this screen. Your own screens from the Dash Editor are at the bottom. Applies at the next launch.",
        "options": options } } ] } })];
    if cur.is_some_and(|s| s.value != current) {
        blocks.push(text_line(&format!("The screen chosen before isn't there any more, so {DEFAULT_SCREEN} is used."), "warn"));
    }
    if let Some(s) = cur {
        if let Some(p) = &s.preview {
            blocks.push(json!({ "image": { "path": p.to_string_lossy(), "width": 960, "height": 576, "fit": "contain", "caption": format!("{}: the race page", s.label) } }));
        } else {
            blocks.push(text_line("This screen has no picture yet. Open it in the Dash Editor and save it to make one.", "muted"));
        }
        if let Some(id) = s.value.strip_prefix("custom:") {
            blocks.push(json!({ "buttons": [ { "id": format!("edit:{id}"), "label": "Edit in the Dash Editor", "icon": "pencil" } ] }));
        }
    }
    blocks
}

// 2.2.4: the Setup Instructions tab, as the user wrote it: each step's title, its lines, its pictures (number, width,
// height as shown)
type SetupStep = (&'static str, &'static [&'static str], &'static [(u32, u32, u32)]);
const SETUP_STEPS: &[SetupStep] = &[
    ("ENABLE TELEMETRY", &["Go to Settings->Telemetry Settings"], &[(1, 670, 289)]),
    ("TURN UDP TELEMETRY ON", &["Set UDP format to 2025 for the 25 cars, 2026 for the 26 cars."], &[(2, 900, 564)]),
    ("ASSIGN UDP ACTION BUTTON", &["Go to Settings->Controls, Vibration  & Force Feedback"], &[(3, 666, 289)]),
    ("EDIT YOUR CONTROL SCHEME",
     &["Whatever controller you are using (or a wheel) will have a green tick next to it. Select it, and then select EDIT."],
     &[(4, 900, 643), (5, 900, 347)]),
    ("SCROLL DOWN TO THE BOTTOM AND ASSIGN A UDP ACTION BUTTON",
     &["The UDP buttons are located at the bottom of the list. Action 1 is the default for the screen swap, assign it to whatever you like. You can ignore any binding conflicts."],
     &[(6, 900, 653)]),
];

fn settings_tab(s: &Value) -> Vec<Value> {
    let opt = |v: &str, l: &str| json!({ "value": v, "label": l });
    let wheel = vec![
        json!({ "slider": { "id": "page_action", "label": "Page button (UDP Action)", "value": s["page_action"], "min": 0, "max": 12, "step": 1,
            "help": "Bind a button (wheel, controller or keyboard) to this \"UDP Action\" in the game's Controls menu: it steps through the race, car and pit pages. 0 turns it off. Needs the game's UDP telemetry on." } }),
        json!({ "select": { "id": "delta_ref", "label": "Delta against", "value": s["delta_ref"], "options": [opt("previous", "Previous lap"), opt("best", "Best lap")],
            "help": "What the live delta compares your lap with: the previous lap or your best lap of the session." } }),
        json!({ "select": { "id": "shift_lights", "label": "Shift lights", "value": s["shift_lights"], "options": [opt("all", "All at once"), opt("progressive", "Progressive")],
            "help": "The last five rev lights (purple): all at once at the shift point, as the game has them, or one by one as the revs rise, like the greens." } }),
        json!({ "select": { "id": "side_lights", "label": "Side lights in overtake", "value": s["side_lights"], "options": [opt("blue", "Blue"), opt("white", "White"), opt("off", "Off")],
            "help": "The three lights on each side of the screen light up while overtake or boost is on. The game's own pit and safety car flashing comes first." } }),
    ];
    // 2.3.1: Calls became Popups: every pop-up and alert can be turned off (the full screen / pop-up ones, then the
    // alerts along the bottom row or in a screen's alert panel)
    let screens = vec![
        json!({ "toggle": { "id": "start_lights", "label": "Start lights", "value": s["start_lights"], "help": "The start lights across the whole screen at a race start. Off keeps the normal page." } }),
        json!({ "toggle": { "id": "pop_formation", "label": "Formation lap", "value": s["pop_formation"], "help": "FORMATION LAP over the whole screen as the formation lap starts." } }),
        json!({ "toggle": { "id": "pop_red", "label": "Red flag", "value": s["pop_red"], "help": "The red flag screen (on the team screens: the RED FLAG alert)." } }),
        json!({ "toggle": { "id": "pop_sc", "label": "Safety car / VSC", "value": s["pop_sc"], "help": "The safety car and VSC screens when they come out, and SC IN THIS LAP / VSC ENDING. The safety car pages still show." } }),
        json!({ "toggle": { "id": "pop_slow", "label": "SC delta warning", "value": s["pop_slow"], "help": "SLOW DOWN with the delta when you go under the safety car delta." } }),
        json!({ "toggle": { "id": "pop_yellow", "label": "Yellow flag", "value": s["pop_yellow"], "help": "The yellow flag screen." } }),
        json!({ "toggle": { "id": "pop_blue", "label": "Blue flag", "value": s["pop_blue"], "help": "The blue flag screen (on the team screens: the BLUE FLAG alert)." } }),
        json!({ "toggle": { "id": "pop_green", "label": "Green flag", "value": s["pop_green"], "help": "GREEN FLAG when a safety car, VSC or yellow clears." } }),
        json!({ "toggle": { "id": "pop_limiter", "label": "Pit limiter", "value": s["pop_limiter"], "help": "The pit limiter screen with your speed in the pit lane." } }),
        json!({ "toggle": { "id": "pop_penalties", "label": "Penalties", "value": s["pop_penalties"], "help": "Time penalties, drive throughs, stop-go penalties and disqualifications." } }),
        json!({ "toggle": { "id": "pop_warnings", "label": "Track limits and warnings", "value": s["pop_warnings"], "help": "TRACK LIMITS and WARNINGS with their count." } }),
        json!({ "toggle": { "id": "pop_invalid", "label": "Lap invalid", "value": s["pop_invalid"], "help": "LAP INVALID with the reason." } }),
        json!({ "toggle": { "id": "pop_overtake", "label": "Overtake / DRS", "value": s["pop_overtake"], "help": "OVERTAKE (or DRS) ENABLED and DISABLED." } }),
        json!({ "toggle": { "id": "pop_settings", "label": "Setting changes", "value": s["pop_settings"], "help": "Brake bias, fuel mix and differential changes as you make them. Needs the game's UDP telemetry on." } }),
        json!({ "toggle": { "id": "pop_ers", "label": "ERS mode changes", "value": s["pop_ers"], "help": "ERS MODE with the new mode (none, medium, hotlap, overtake; boost on the 2026 cars) each time it changes. Off by default: overtake and boost change it often. The side lights still turn blue in overtake." } }),
        json!({ "toggle": { "id": "pop_final", "label": "Final lap", "value": s["pop_final"], "help": "FINAL LAP as the last lap starts." } }),
        json!({ "toggle": { "id": "pop_chequered", "label": "Chequered flag", "value": s["pop_chequered"], "help": "The chequered flag, and your finishing position." } }),
        json!({ "toggle": { "id": "pop_dnf", "label": "DNF / retirement", "value": s["pop_dnf"], "help": "Your own DNF, NOT CLASSIFIED or RETIRED screen (also Immersive Pitstops' retirements)." } }),
        json!({ "toggle": { "id": "pop_pitstop", "label": "Pit stop problems", "value": s["pop_pitstop"], "help": "Stuck wheel nuts, loose wheels and wheels coming off (Immersive Pitstops), yours and other cars'." } }),
        json!({ "toggle": { "id": "pop_turbo", "label": "Charge turbo / turbo full", "value": s["pop_turbo"], "help": "Spool Up's CHARGE TURBO and TURBO FULL screens at the start. Applies at the next launch." } }),
    ];
    let alerts = vec![
        json!({ "toggle": { "id": "radio_tags", "label": "Engineer radio tags", "value": s["radio_tags"], "help": "Your race engineer's important calls (box confirmed, damage, weather and so on) as short tags." } }),
        json!({ "toggle": { "id": "undercut", "label": "Undercut alerts", "value": s["undercut"], "help": "When your pit window comes: UNDERCUT CHANCE when the car ahead is within 3 s (pit to undercut it), UNDERCUT THREAT when the car behind pits from within 3 s (pit to cover it). Needs the game's UDP telemetry on." } }),
        json!({ "toggle": { "id": "pace_targets", "label": "Catch / hold lap times", "value": s["pace_targets"], "help": "Once a lap, the lap time you need to catch the car ahead by the flag (CATCH), or to stay ahead of a quicker car behind (HOLD)." } }),
        json!({ "toggle": { "id": "pop_fastest", "label": "Fastest lap", "value": s["pop_fastest"], "help": "FASTEST LAP with the driver and the time." } }),
        json!({ "toggle": { "id": "pop_retired", "label": "Other drivers' retirements", "value": s["pop_retired"], "help": "RETIRED with the driver when another car retires." } }),
        json!({ "toggle": { "id": "pop_contact", "label": "Contact", "value": s["pop_contact"], "help": "CONTACT with the driver you touched." } }),
        json!({ "toggle": { "id": "pop_backmarker", "label": "Backmarkers", "value": s["pop_backmarker"], "help": "BACKMARKER as you come up to a lapped car." } }),
        json!({ "toggle": { "id": "pop_pitwindow", "label": "Pit window open", "value": s["pop_pitwindow"], "help": "PIT WINDOW OPEN as your pit window opens." } }),
        json!({ "toggle": { "id": "pop_rain", "label": "Rain forecast", "value": s["pop_rain"], "help": "RAIN IN … MIN when rain is coming in the forecast." } }),
        json!({ "toggle": { "id": "pop_damage", "label": "Wing damage", "value": s["pop_damage"], "help": "FRONT WING DAMAGE and REAR WING DAMAGE." } }),
        json!({ "toggle": { "id": "pop_tyrewear", "label": "Tyre wear", "value": s["pop_tyrewear"], "help": "TYRE WEAR when a tyre passes 75 %." } }),
        json!({ "toggle": { "id": "pop_puncture", "label": "Punctures", "value": s["pop_puncture"], "help": "SLOW PUNCTURE and FULL PUNCTURE." } }),
        json!({ "toggle": { "id": "pop_sectors", "label": "Yellow sectors", "value": s["pop_sectors"], "help": "YELLOW SECTOR and SECTOR CLEAR." } }),
    ];
    let wear = vec![
        json!({ "slider": { "id": "wear_amber", "label": "Amber from", "value": s["wear_amber"], "min": 10, "max": 90, "step": 5, "unit": "%", "help": "Tyre wear from this shows amber." } }),
        json!({ "slider": { "id": "wear_red", "label": "Red from", "value": s["wear_red"], "min": 20, "max": 100, "step": 5, "unit": "%", "help": "Tyre wear from this shows red." } }),
    ];
    let files = vec![
        json!({ "toggle": { "id": "ferrari_screen", "label": "Ferrari wheel screen fix", "value": is_on(&s["ferrari_screen"]),
            "help": "Maps the 2025 and 2026 Ferrari's wheel screens straight, so the display isn't bent or cut off at the top. Turn it off if another mod replaces the Ferrari's car model. Applies at the next launch." } }),
        json!({ "toggle": { "id": "verbose", "label": "Debug log", "value": s["verbose"], "help": "Write the display's lap timing and values to swofty/loader.log every 10 seconds." } }),
    ];
    // each card its own form id: a form keeps its state by id
    let card = |id: &str, title: &str, sub: &str, fields: Vec<Value>| json!({ "card": { "title": title, "subtitle": sub, "blocks": [ { "form": { "id": format!("settings:{id}"), "live": true, "columns": 1, "fields": fields } } ] } });
    let form = |id: &str, fields: Vec<Value>| json!({ "form": { "id": format!("settings:{id}"), "live": true, "columns": 2, "fields": fields } });
    vec![
        json!({ "grid": { "columns": 2, "blocks": [
            card("wheel", "On the wheel", "Pages, delta and lights", wheel),
            card("wear", "Tyre wear", "When the wear figures change colour", wear),
            card("files", "Game files and log", "The Ferrari fix applies at the next launch", files),
        ] } }),
        json!({ "card": { "title": "Popups", "subtitle": "Turn off any pop-up or alert you don't want", "blocks": [
            text_line("Screens and pop-ups", "muted"),
            form("popups", screens),
            text_line("Alerts (the bottom row, or the screen's alert panel)", "muted"),
            form("alerts", alerts),
        ] } }),
    ]
}

fn file_name(p: &str) -> String {
    Path::new(p).file_name().and_then(|s| s.to_str()).unwrap_or(p).to_owned()
}

fn now_ms() -> u128 {
    std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_millis()).unwrap_or(0)
}

fn new_id(k: usize) -> String {
    format!("l{}", now_ms() + k as u128)
}

/// Seconds since 1970 as a civil date (Howard Hinnant's algorithm).
fn civil(secs: u64) -> String {
    let z = (secs / 86400) as i64 + 719468;
    let era = z.div_euclid(146097);
    let doe = z - era * 146097;
    let yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    let y = yoe + era * 400 + (m <= 2) as i64;
    format!("{y:04}-{m:02}-{d:02}")
}

/// The shared switch list ("pages switch colour" lines) as a texture: 64 pixels a row, a bit a pixel (alpha 255 for 1),
/// the first 16 bits the text's length in bytes. Black and white survive BC7 exactly.
pub fn tps_texture(list: &[[String; 3]]) -> (Vec<u8>, Vec<u8>, Vec<u8>) {
    let text: String = list.iter().map(|[a, b, c]| format!("{a} {b} {c}\n")).collect();
    let mut bytes = (text.len() as u16).to_le_bytes().to_vec();
    bytes.extend(text.as_bytes());
    let bits = bytes.len() * 8;
    let w = 64;
    let h = (bits.div_ceil(w)).div_ceil(4).max(1) * 4;
    let mut alpha = vec![0u8; w * h];
    for (i, byte) in bytes.iter().enumerate() {
        for k in 0..8 {
            if byte >> k & 1 == 1 {
                alpha[i * 8 + k] = 255;
            }
        }
    }
    let view_res = format!("eaid://ui_package/art/textures/{TPS_TAG}.tif");
    (texture::surface_head(w as u32, h as u32), texture::bc7_white(&alpha, w, h), texture::view(&format!("{view_res}.image"), None))
}

pub fn run() {
    let mut host = Host { lines: std::io::stdin().lock().lines(), out: std::io::stdout().lock(), next: 0 };
    // the addon folder: bin/<helper>.exe's parent's parent (the launcher also runs the helper in it)
    let addon_dir = std::env::current_exe().ok().and_then(|p| p.parent()?.parent().map(Path::to_path_buf))
        .filter(|d| d.join("swofty.json").exists())
        .or_else(|| std::env::current_dir().ok())
        .unwrap_or_default();
    let mut app = App { data_dir: PathBuf::new(), cache_dir: PathBuf::new(), addon_dir, vanilla: false, tab: "screen".into(), seen: String::new(), editor: None };
    while let Some(Ok(line)) = host.lines.next() {
        let Ok(msg) = serde_json::from_str::<Value>(&line) else { continue };
        let p = &msg["params"];
        if msg.get("id").is_none() {
            if msg["method"] == "profile" {
                app.vanilla = p["vanilla"] == json!(true);
            }
            continue;
        }
        let result = match msg["method"].as_str().unwrap_or_default() {
            "hello" => {
                app.data_dir = PathBuf::from(p["data_dir"].as_str().unwrap_or_default());
                app.cache_dir = PathBuf::from(p["cache_dir"].as_str().unwrap_or_default());
                app.vanilla = p["profile"]["vanilla"] == json!(true);
                std::fs::create_dir_all(&app.cache_dir).ok();
                std::fs::create_dir_all(&app.data_dir).ok();
                Ok(json!({ "api": API }))
            }
            "view" if p["section"] == SECTION => app.view(),
            "event" => app.event(&mut host, &p["event"]),
            "tick" => {
                app.tick(&mut host);
                Ok(Value::Null)
            }
            "build" => app.build(&mut host, p),
            "summary" | "import" | "command" => Ok(Value::Null),
            m => Err(format!("Driver Display's helper doesn't handle {m}")),
        };
        let reply = match result {
            Ok(r) => json!({ "id": msg["id"], "result": r }),
            Err(e) => json!({ "id": msg["id"], "error": e }),
        };
        host.send(&reply);
    }
}
