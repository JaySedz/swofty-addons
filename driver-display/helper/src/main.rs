//! Driver Display launcher helper: imports Dash Editor layouts and builds them into the wheel screen (launcher.rs).
//! The screen build is ported from tools/*.py; `selftest` checks each port against the Python's output.

mod build;
mod convert;
mod erp;
mod gamefont;
mod img;
mod launcher;
mod layout;
mod pkg;
mod popfit;
mod pyrand;
mod text;
mod texture;

use std::fs;

fn fnv64(b: &[u8]) -> u64 {
    let mut h: u64 = 0xcbf29ce484222325;
    for c in b {
        h = (h ^ *c as u64).wrapping_mul(0x100000001b3);
    }
    h
}

fn selftest(args: &[String]) -> Result<(), String> {
    match args.first().map(String::as_str) {
        // every !pkg file read and laid out again must come back byte for byte
        Some("pkg") => {
            let mut bad = 0;
            for p in &args[1..] {
                let d = fs::read(p).map_err(|e| format!("{p}: {e}"))?;
                let t = pkg::read(&d).map_err(|e| format!("{p}: {e}"))?;
                let back = pkg::assemble(&t);
                let same = back == d;
                bad += !same as i32;
                println!("{} {p} ({} bytes)", if same { "same" } else { "DIFFERENT" }, d.len());
            }
            if bad > 0 { Err(format!("{bad} file(s) differ")) } else { Ok(()) }
        }
        // BC7 vectors from tools: (w u32, h u32, alpha w*h, the Python's blocks)
        Some("bc7") => {
            let d = fs::read(&args[1]).map_err(|e| e.to_string())?;
            let (mut o, mut n, mut bad) = (0usize, 0, 0);
            while o < d.len() {
                let w = u32::from_le_bytes(d[o..o + 4].try_into().unwrap()) as usize;
                let h = u32::from_le_bytes(d[o + 4..o + 8].try_into().unwrap()) as usize;
                o += 8;
                let alpha = &d[o..o + w * h];
                o += w * h;
                let want = &d[o..o + w * h];
                o += w * h;
                bad += (texture::bc7_white(alpha, w, h) != want) as i32;
                n += 1;
            }
            println!("bc7: {n} images, {bad} different");
            if bad > 0 { Err("bc7 differs".into()) } else { Ok(()) }
        }
        // an archive's entries and each fragment's hash, to compare with the Python's listing
        Some("erp") => {
            let f = fs::read(&args[1]).map_err(|e| e.to_string())?;
            for e in erp::entries(&f)? {
                let mut hs = Vec::new();
                for fr in &e.frags {
                    hs.push(format!("{}:{:016x}", fr.name, fnv64(&erp::fragment(&f, fr)?)));
                }
                println!("{}\t{}\t{}", e.name, e.rtype, hs.join(" "));
            }
            Ok(())
        }
        // a material and a binding from given inputs, written for the Python's to be compared with
        Some("material") => {
            let stock = fs::read(&args[1]).map_err(|e| e.to_string())?;
            let rgba: Vec<u8> = args[3].split(',').map(|x| x.parse().unwrap()).collect();
            let m = texture::material(&stock, &args[2], &rgba, args.get(4).map(|s| s == "uber").unwrap_or(false))?;
            fs::write(&args[5.min(args.len() - 1)], m).map_err(|e| e.to_string())
        }
        Some("binding") => {
            let pairs: Vec<(String, String)> =
                args[2..].chunks(2).map(|c| (c[0].clone(), c[1].clone())).collect();
            fs::write(&args[1], texture::binding(&pairs)).map_err(|e| e.to_string())
        }
        Some("view") => {
            let mut v = texture::view(&args[2], args.get(3).map(|s| s.parse().unwrap()));
            v.extend(texture::surface_head(640, 360));
            fs::write(&args[1], v).map_err(|e| e.to_string())
        }
        // 2.3.10: the game's wheel font out of fonts_efigs_r_p.erp: <erp> <out.ttf>, with its cap height and a few widths
        Some("gamefont") => {
            let ttf = gamefont::extract(&fs::read(&args[1]).map_err(|e| e.to_string())?)?;
            fs::write(&args[2], &ttf).map_err(|e| e.to_string())?;
            let f = ab_glyph::FontVec::try_from_vec(ttf.clone()).map_err(|e| e.to_string())?;
            let m = gamefont::metrics(&f).ok_or("no metrics")?;
            println!("{} bytes, cap {:.4} em, 0 {:.3} A {:.3} PERSONAL BEST {:.3} caps", ttf.len(), m.cap_em, m.widths[&'0'], m.widths[&'A'],
                     "PERSONAL BEST".chars().map(|c| m.widths[&c]).sum::<f64>());
            Ok(())
        }
        // one text drawn by the helper's own font rendering: <out.png> <w> <h> <x> <y> <text> <size> <anchor>
        // (2.3.10: DD_FONT=<ttf> draws it in that font, the game's)
        Some("text") => {
            let mut td = match std::env::var("DD_FONT") {
                Ok(f) => text::TextDraw::game(std::path::Path::new(&f))?,
                Err(_) => text::TextDraw::bahnschrift()?,
            };
            let (w, h): (usize, usize) = (args[2].parse().unwrap(), args[3].parse().unwrap());
            let l = td.layer(w, h, args[4].parse().unwrap(), args[5].parse().unwrap(), &args[6], args[7].parse().unwrap(), &args[8])?;
            fs::write(&args[1], l.png()?).map_err(|e| e.to_string())
        }
        // the whole screen build: <game> <stock cache> <screen folder> <id> <text oracle folder or -> <out>
        Some("build") => {
            let (game, cache, sdir, sid, oracle, out) = (&args[1], &args[2], &args[3], &args[4], &args[5], &args[6]);
            let gf = build::GameFiles::load(std::path::Path::new(game), std::path::Path::new(cache))?;
            let sdir = std::path::PathBuf::from(sdir);
            let spec: serde_json::Value = serde_json::from_slice(&fs::read(sdir.join("screen.json")).map_err(|e| e.to_string())?)
                .map_err(|e| e.to_string())?;
            let pic = |name: &str| -> Result<img::Gray, String> {
                Ok(img::decode_png_gray(&fs::read(sdir.join(name)).map_err(|e| format!("{name}: {e}"))?)?.0)
            };
            let mut td = if oracle == "-" { text::TextDraw::bahnschrift()? } else { text::TextDraw::oracle(std::path::Path::new(oracle)) };
            let outp = format!("ui/{sid}");
            let t = std::time::Instant::now();
            let built = build::build(&gf, &spec, &pic, sid, &outp, &mut td)?;
            let out = std::path::Path::new(out);
            fs::create_dir_all(out.join(&outp).join("tex")).map_err(|e| e.to_string())?;
            fs::write(out.join(&outp).join("lcd_display.idf"), &built.lcd).map_err(|e| e.to_string())?;
            fs::write(out.join(&outp).join("race_assets_f1.ui"), &built.tpl).map_err(|e| e.to_string())?;
            for (rel, data) in &built.files {
                if let Some(dir) = out.join(rel).parent() {
                    fs::create_dir_all(dir).ok(); // 2.2.6: clips/ too
                }
                fs::write(out.join(rel), data).map_err(|e| format!("{rel}: {e}"))?;
            }
            fs::write(out.join(&outp).join("ops.json"), serde_json::to_vec_pretty(&serde_json::json!({"schema_version": 1, "ops": built.ops})).unwrap())
                .map_err(|e| e.to_string())?;
            fs::write(out.join(&outp).join("tp_shared.json"), serde_json::to_vec(&built.tp_shared).unwrap()).map_err(|e| e.to_string())?;
            for r in &built.report {
                println!("{r}");
            }
            println!("built in {:.2} s: {} files", t.elapsed().as_secs_f64(), built.files.len());
            Ok(())
        }
        // edits on the stock screen files, as selftest/edit_cmp.py makes them in Python: <folder> <archives...>
        Some("edit") => {
            let dir = std::path::Path::new(&args[1]);
            let rd = |n: &str| fs::read(dir.join(n)).map_err(|e| format!("{n}: {e}"));
            let mut lcd = layout::Layout::read(&rd("stock.idf")?)?;
            let mut tpl = layout::Template::read(&rd("stock.ui")?)?;
            let ops: serde_json::Value = serde_json::from_slice(&rd("ops.json")?).map_err(|e| e.to_string())?;
            let mut rng = pyrand::PyRandom::new(0x5ED2);
            let st = |v: &serde_json::Value| v.as_str().map(str::to_owned);
            let f = |v: &serde_json::Value| v.as_f64();
            let col = |v: &serde_json::Value| v.as_array().map(|a| a.iter().map(|x| x.as_u64().unwrap() as u8).collect::<Vec<u8>>());
            for op in ops.as_array().unwrap() {
                let a = &op.as_array().unwrap()[1..];
                match op[0].as_str().unwrap() {
                    "text" => lcd.add_text(a[0].as_str().unwrap(), a[1].as_str().unwrap(), f(&a[2]).unwrap(), f(&a[3]).unwrap(),
                        st(&a[4]).as_deref(), f(&a[5]), a[6].as_i64().map(|x| x as i32), a[7].as_bool().unwrap(), st(&a[8]).as_deref(), &mut rng)?,
                    "rect" => lcd.add_rect(a[0].as_str().unwrap(), f(&a[1]).unwrap(), f(&a[2]).unwrap(), f(&a[3]).unwrap(), f(&a[4]).unwrap(),
                        a[5].as_i64().unwrap() as i32, st(&a[6]).as_deref(), a[7].as_bool().unwrap(), &mut rng)?,
                    "label" => tpl.add_label(a[0].as_str().unwrap(), a[1].as_str().unwrap(), a[2].as_str().unwrap(), a[3].as_str().unwrap(),
                        a[4].as_str().unwrap(), col(&a[5]).as_deref(), st(&a[6]).as_deref(), a[7].as_bool().unwrap(), &mut rng)?,
                    "group" => {
                        let nodes: Vec<String> = a[1].as_array().unwrap().iter().map(|x| x.as_str().unwrap().to_owned()).collect();
                        let nodes: Vec<&str> = nodes.iter().map(String::as_str).collect();
                        tpl.add_group(a[0].as_str().unwrap(), &nodes, st(&a[2]).as_deref(), a[3].as_bool().unwrap(), col(&a[4]).as_deref(),
                            st(&a[5]).as_deref(), st(&a[6]).as_deref(), &mut rng)?
                    }
                    "move" => lcd.move_node(a[0].as_str().unwrap(), f(&a[1]), f(&a[2]), f(&a[3]), f(&a[4]))?,
                    "hide" => lcd.hide(a[0].as_str().unwrap())?,
                    "bind" => tpl.bind_text(a[0].as_str().unwrap(), a[1].as_str().unwrap(), a[2].as_str().unwrap())?,
                    o => return Err(format!("unknown op {o}")),
                }
            }
            const LCD: &str = "eaid://ui_package/art/osd/components/steering_lcd_display/lcd_display.idf";
            const TPL: &str = "eaid://ui_package/templates/race_assets_f1.ui";
            let mut archives = Vec::new();
            let mut uidf = Vec::new();
            for p in &args[2..] {
                let bytes = fs::read(p).map_err(|e| format!("{p}: {e}"))?;
                let mut res = Vec::new();
                for e in erp::entries(&bytes)? {
                    if e.rtype == "UILayout" || e.rtype == "UIDF" {
                        let data = erp::fragment(&bytes, &e.frags[0])?;
                        if e.rtype == "UIDF" {
                            uidf.push((e.name.clone(), data.clone()));
                        }
                        res.push((e.name, e.rtype, data));
                    }
                }
                archives.push((p.clone(), res));
            }
            let keep = layout::shared_stock_elements(&lcd, &uidf, TPL)?;
            let (g, h, dr) = layout::strip_stock(&mut lcd, &mut tpl, &keep);
            let (w0, w1) = layout::order_widgets(&mut tpl);
            let (n0, n1) = layout::order_nodes(&mut lcd, &tpl);
            let problems = layout::archive_check(&lcd.encode(), &tpl.encode(), &archives, LCD, TPL);
            println!("rust: {g} elements ({h} nodes) out, {dr} paths; colour widgets to {w0} / {w1}, nodes to {n0} / {n1}; archive problems {}", problems.len());
            fs::write(dir.join("rs.idf"), lcd.encode()).map_err(|e| e.to_string())?;
            fs::write(dir.join("rs.ui"), tpl.encode()).map_err(|e| e.to_string())
        }
        // a layout converted: screen.json and the page pictures written to a folder
        Some("convert") => {
            let lay: serde_json::Value = serde_json::from_slice(&fs::read(&args[1]).map_err(|e| e.to_string())?)
                .map_err(|e| e.to_string())?;
            let s = convert::convert(&lay, &args[2], &args[3])?;
            let out = std::path::Path::new(&args[4]);
            fs::create_dir_all(out).map_err(|e| e.to_string())?;
            fs::write(out.join("screen.json"), serde_json::to_vec_pretty(&s.spec).unwrap()).map_err(|e| e.to_string())?;
            for (name, pic) in &s.pictures {
                fs::write(out.join(name), pic.png()?).map_err(|e| e.to_string())?;
            }
            for n in &s.notes {
                println!("note: {n}");
            }
            Ok(())
        }
        _ => Err("selftest pkg <files> | bc7 <vectors> | erp <archive> | material | binding | view | convert <layout> <id> <label> <out>".into()),
    }
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    if args.first().map(String::as_str) == Some("selftest") {
        if let Err(e) = selftest(&args[1..]) {
            eprintln!("selftest: {e}");
            std::process::exit(1);
        }
        return;
    }
    launcher::run();
}
