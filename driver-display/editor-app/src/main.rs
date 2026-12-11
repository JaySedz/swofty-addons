//! Driver Display's Dash Editor in its own window (2.0.6).
//!
//! The Driver Display page in the launcher starts it (bin/dd-editor.exe --layouts <data_dir/layouts> --cache <dir>
//! [--open <id>]). It shows editor/dash-editor.html in a WebView2 window; nothing is loaded from the web.
//! 2.3.15: the page is read from bin/dash-editor.html beside the exe (see page()), so editor-only changes ship without a
//! new exe; the copy built in here is only the fallback.
//! The page saves through window.ipc: the layout as <layouts>/<id>.json and a picture of its race page as <id>.png,
//! which the launcher page lists in its Screen dropdown. While it runs it watches <layouts>/.request: the launcher
//! page writes it when Edit is pressed on a screen while the editor is already open.
#![windows_subsystem = "windows"]

use serde_json::{Value, json};
use std::path::{Path, PathBuf};
use tao::event::{Event, WindowEvent};
use tao::event_loop::{ControlFlow, EventLoopBuilder};
use tao::window::{Icon, WindowBuilder};
use wry::http::{Response, header::CONTENT_TYPE};
use wry::{WebContext, WebViewBuilder};

/// The fallback page: the one built in (used when no page file is found beside the exe)
const PAGE: &str = include_str!("../../editor/dash-editor.html");
const ICON: &[u8] = include_bytes!("../../icon.png");

enum UserEvent {
    Ipc(String),
    Request(Option<String>),
    Title(String),
}

fn arg(name: &str) -> Option<String> {
    let a: Vec<String> = std::env::args().collect();
    a.iter().position(|x| x == name).and_then(|i| a.get(i + 1).cloned())
}

/// The saved screens: [{id, name, layout}] (layout: the file's text), by name.
fn screens(dir: &Path) -> Vec<Value> {
    let mut out = Vec::new();
    if let Ok(list) = std::fs::read_dir(dir) {
        for e in list.flatten() {
            let p = e.path();
            if p.extension().is_none_or(|x| x != "json") {
                continue;
            }
            let Ok(text) = std::fs::read_to_string(&p) else { continue };
            let Ok(v) = serde_json::from_str::<Value>(&text) else { continue };
            let id = p.file_stem().and_then(|s| s.to_str()).unwrap_or("").to_owned();
            let name = v["name"].as_str().filter(|s| !s.trim().is_empty()).unwrap_or(&id).to_owned();
            out.push(json!({ "id": id, "name": name, "layout": text }));
        }
    }
    out.sort_by_key(|v| v["name"].as_str().unwrap_or("").to_lowercase());
    out
}

fn b64_decode(s: &str) -> Option<Vec<u8>> {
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
    let bytes: Vec<u8> = s.bytes().filter(|c| !c.is_ascii_whitespace() && *c != b'=').collect();
    let mut out = Vec::with_capacity(bytes.len() * 3 / 4);
    for chunk in bytes.chunks(4) {
        let mut n = 0u32;
        for (i, c) in chunk.iter().enumerate() {
            n |= val(*c)? << (18 - 6 * i);
        }
        out.push((n >> 16) as u8);
        if chunk.len() > 2 {
            out.push((n >> 8) as u8);
        }
        if chunk.len() > 3 {
            out.push(n as u8);
        }
    }
    Some(out)
}

/// 2.3.10: the game font for the page (it goes into the page's @font-face and into the saved pictures as data)
fn b64_encode(b: &[u8]) -> String {
    const T: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let mut out = String::with_capacity(b.len().div_ceil(3) * 4);
    for c in b.chunks(3) {
        let n = (c[0] as u32) << 16 | (*c.get(1).unwrap_or(&0) as u32) << 8 | *c.get(2).unwrap_or(&0) as u32;
        for i in 0..4 {
            out.push(if i <= c.len() { T[(n >> (18 - 6 * i) & 63) as usize] as char } else { '=' });
        }
    }
    out
}

fn new_id() -> String {
    let ms = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_millis()).unwrap_or(0);
    format!("l{ms}")
}

/// A safe file stem: the id the page sent back (one we gave it) or a new one.
fn valid_id(id: &str) -> bool {
    !id.is_empty() && id.len() <= 40 && id.chars().all(|c| c.is_ascii_alphanumeric() || c == '_' || c == '-')
}

fn save(dir: &Path, msg: &Value) -> Result<Value, String> {
    let name = msg["name"].as_str().unwrap_or("").trim().to_owned();
    if name.is_empty() {
        return Err("Name your screen first".into());
    }
    let mut layout: Value = serde_json::from_str(msg["layout"].as_str().unwrap_or("")).map_err(|e| format!("The layout couldn't be read: {e}"))?;
    layout["name"] = json!(name);
    let id = msg["id"].as_str().filter(|s| valid_id(s)).map(str::to_owned).unwrap_or_else(new_id);
    std::fs::create_dir_all(dir).map_err(|e| format!("The screens folder couldn't be made: {e}"))?;
    let text = serde_json::to_string_pretty(&layout).map_err(|e| e.to_string())?;
    // the picture first: the launcher page sees the layout appear and shows its picture with it
    let png = dir.join(format!("{id}.png"));
    match msg["png"].as_str().and_then(b64_decode).filter(|b| b.starts_with(b"\x89PNG")) {
        Some(b) => std::fs::write(&png, b).map_err(|e| format!("The picture couldn't be saved: {e}"))?,
        None => {
            std::fs::remove_file(&png).ok();
        }
    }
    let tmp = dir.join(format!("{id}.json.tmp"));
    std::fs::write(&tmp, text).map_err(|e| format!("The screen couldn't be saved: {e}"))?;
    std::fs::rename(&tmp, dir.join(format!("{id}.json"))).map_err(|e| format!("The screen couldn't be saved: {e}"))?;
    Ok(json!({ "id": id, "name": name, "screens": screens(dir) }))
}

/// 2.3.15: the editor page. In order: --page <file>; dash-editor.html beside the exe (the package's bin/); editor/dash-editor.html
/// up the exe's folders (the source tree, for editor-app/target/.../release while building); else the built-in copy. A
/// file only counts when it looks like the editor page. The page and this app talk through window.DD_APP and window.ipc
/// (save, close, rendered): a page that needs more than that still needs a new exe.
fn page() -> (String, String) {
    let ok = |p: &Path| std::fs::read_to_string(p).ok().filter(|t| t.contains("Driver Display Dash Editor") && t.contains("dd-layout-1"));
    let mut tries: Vec<PathBuf> = arg("--page").map(PathBuf::from).into_iter().collect();
    if let Some(dir) = std::env::current_exe().ok().and_then(|e| e.parent().map(Path::to_path_buf)) {
        tries.push(dir.join("dash-editor.html"));
        tries.extend(dir.ancestors().skip(1).take(5).map(|d| d.join("editor").join("dash-editor.html")));
    }
    for p in tries {
        if let Some(t) = ok(&p) {
            return (t, p.display().to_string());
        }
    }
    (PAGE.to_owned(), "built in".to_owned())
}

fn icon() -> Option<Icon> {
    let dec = png::Decoder::new(ICON);
    let mut r = dec.read_info().ok()?;
    let mut buf = vec![0; r.output_buffer_size()];
    let info = r.next_frame(&mut buf).ok()?;
    let rgba: Vec<u8> = match info.color_type {
        png::ColorType::Rgba => buf[..info.buffer_size()].to_vec(),
        png::ColorType::Rgb => buf[..info.buffer_size()].chunks(3).flat_map(|c| [c[0], c[1], c[2], 255]).collect(),
        _ => return None,
    };
    if info.bit_depth != png::BitDepth::Eight {
        return None;
    }
    Icon::from_rgba(rgba, info.width, info.height).ok()
}

fn main() {
    // 2.3.9, Linux: WebKitGTK's DMA-BUF renderer draws a blank window with some drivers (NVIDIA, VMs); the editor
    // doesn't need it. A user's own setting wins. (Set before any thread starts.)
    #[cfg(target_os = "linux")]
    if std::env::var_os("WEBKIT_DISABLE_DMABUF_RENDERER").is_none() {
        unsafe { std::env::set_var("WEBKIT_DISABLE_DMABUF_RENDERER", "1") };
    }
    let layouts = PathBuf::from(arg("--layouts").unwrap_or_else(|| "layouts".into()));
    let cache = arg("--cache").map(PathBuf::from).unwrap_or_else(|| std::env::temp_dir().join("dd-editor"));
    std::fs::create_dir_all(&layouts).ok();
    std::fs::create_dir_all(&cache).ok();
    let open = arg("--open");
    // --render <layout.json | template:<id>> --out <png>: the race page picture of a layout, then exit (the build
    // tools make the released screens' pictures with it)
    let render = arg("--render").map(|r| match r.strip_prefix("template:") {
        Some(t) => json!({ "template": t }),
        None => json!({ "layout": std::fs::read_to_string(&r).unwrap_or_default() }),
    });
    let out = arg("--out").map(PathBuf::from);
    // 2.3.10: --font <ttf>: the game's wheel font, which the helper took from the player's install (never shipped); the
    // page draws in it, so the editor shows the screen exactly as the wheel will
    let font: Option<Vec<u8>> = arg("--font").and_then(|f| std::fs::read(f).ok()).filter(|b| b.len() > 12);
    let (page, page_from) = page();
    if std::env::args().any(|a| a == "--which-page") {
        println!("{page_from}");
        return;
    }
    let page: &'static [u8] = Box::leak(page.into_bytes().into_boxed_slice());

    let event_loop = EventLoopBuilder::<UserEvent>::with_user_event().build();
    let window = WindowBuilder::new()
        .with_title("Dash Editor · Driver Display")
        .with_inner_size(tao::dpi::LogicalSize::new(1480.0, 900.0))
        .with_min_inner_size(tao::dpi::LogicalSize::new(1000.0, 640.0))
        .with_window_icon(icon())
        .with_visible(render.is_none())
        .build(&event_loop)
        .expect("the window");
    if render.is_none() {
        window.set_maximized(true);
    }

    let init = format!("window.DD_APP = {};", json!({ "screens": screens(&layouts), "open": open, "render": render, "gameFont": font.as_deref().map(b64_encode) }));
    let proxy = event_loop.create_proxy();
    let mut ctx = WebContext::new(Some(cache.join(if render.is_some() { "webview-render" } else { "webview" })));
    let webview = WebViewBuilder::new_with_web_context(&mut ctx)
        .with_initialization_script(&init)
        .with_custom_protocol("dd".into(), |_id, _req| {
            Response::builder().header(CONTENT_TYPE, "text/html; charset=utf-8").body(std::borrow::Cow::Borrowed(page)).unwrap()
        })
        .with_url("dd://app/")
        .with_ipc_handler({
            let proxy = proxy.clone();
            move |req| {
                proxy.send_event(UserEvent::Ipc(req.body().clone())).ok();
            }
        })
        // the window's title follows the page's: the screen's name, * while it has unsaved changes
        .with_document_title_changed_handler(move |t| {
            proxy.send_event(UserEvent::Title(t)).ok();
        })
        .with_devtools(cfg!(debug_assertions));
    // 2.3.8: on Linux the page is WebKitGTK, put into the window's GTK box (wry's way with tao there)
    #[cfg(target_os = "linux")]
    let webview = {
        use tao::platform::unix::WindowExtUnix;
        use wry::WebViewBuilderExtUnix;
        webview.build_gtk(window.default_vbox().expect("the window's GTK box"))
            .expect("the editor page (is WebKitGTK 4.1 installed? e.g. libwebkit2gtk-4.1-0)")
    };
    #[cfg(not(target_os = "linux"))]
    let webview = webview.build(&window).expect("the editor page (is the WebView2 runtime installed?)");

    // the launcher page's Edit while the editor is open
    let proxy = event_loop.create_proxy();
    let req_path = layouts.join(".request");
    std::thread::spawn(move || {
        let stamp = |p: &Path| std::fs::metadata(p).and_then(|m| m.modified()).ok();
        let mut seen = stamp(&req_path);
        loop {
            std::thread::sleep(std::time::Duration::from_millis(400));
            let now = stamp(&req_path);
            if now != seen {
                seen = now;
                let id = std::fs::read_to_string(&req_path).ok().and_then(|t| serde_json::from_str::<Value>(&t).ok()).and_then(|v| v["open"].as_str().map(str::to_owned));
                if proxy.send_event(UserEvent::Request(id)).is_err() {
                    break;
                }
            }
        }
    });

    let mut close_asked: Option<std::time::Instant> = None;
    event_loop.run(move |event, _, flow| {
        *flow = ControlFlow::Wait;
        match event {
            Event::WindowEvent { event: WindowEvent::CloseRequested, .. } => {
                // the page asks first when there are unsaved changes; a page that doesn't answer lets a second close through
                if close_asked.is_some_and(|t| t.elapsed().as_secs() >= 2) {
                    *flow = ControlFlow::Exit;
                } else {
                    close_asked = Some(std::time::Instant::now());
                    webview.evaluate_script("window.ddClose ? window.ddClose() : window.ipc.postMessage('{\"cmd\":\"close\"}')").ok();
                }
            }
            Event::UserEvent(UserEvent::Ipc(body)) => {
                let msg: Value = serde_json::from_str(&body).unwrap_or(Value::Null);
                match msg["cmd"].as_str() {
                    Some("close") => *flow = ControlFlow::Exit,
                    Some("rendered") => {
                        let ok = match (msg["png"].as_str().and_then(b64_decode), &out) {
                            (Some(b), Some(o)) => std::fs::write(o, b).is_ok(),
                            _ => false,
                        };
                        if !ok {
                            eprintln!("render failed: {}", msg["error"]);
                            std::process::exit(1);
                        }
                        *flow = ControlFlow::Exit;
                    }
                    Some("save") => {
                        let js = match save(&layouts, &msg) {
                            Ok(r) => format!("window.ddSaved({r})"),
                            Err(e) => format!("window.ddError({})", json!(e)),
                        };
                        webview.evaluate_script(&js).ok();
                    }
                    _ => {}
                }
                if msg["cmd"] != "close" {
                    close_asked = None;
                }
            }
            Event::UserEvent(UserEvent::Title(t)) => window.set_title(&t),
            Event::UserEvent(UserEvent::Request(id)) => {
                window.set_minimized(false);
                window.set_focus();
                if let Some(id) = id {
                    let js = format!("window.ddOpen && window.ddOpen({}, {})", json!(id), json!(screens(&layouts)));
                    webview.evaluate_script(&js).ok();
                }
            }
            _ => {}
        }
    });
}
