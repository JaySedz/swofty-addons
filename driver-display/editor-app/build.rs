// Puts Windows version information (Properties > Details) into the exe, plus its application manifest,
// from ../res/editor.rc and the addon version in ../swofty.json. Uses the Windows SDK's rc.exe; no extra crates.
use std::{env, fs, path::PathBuf, process::Command};

fn find_rc() -> Option<PathBuf> {
    if let Ok(p) = env::var("RC") {
        return Some(PathBuf::from(p));
    }
    let kits = PathBuf::from(r"C:\Program Files (x86)\Windows Kits\10\bin");
    let mut vers: Vec<PathBuf> = fs::read_dir(&kits).ok()?.flatten().map(|e| e.path().join(r"x64\rc.exe")).filter(|p| p.exists()).collect();
    vers.sort();
    vers.pop()
}

fn main() {
    println!("cargo:rerun-if-changed=../swofty.json");
    println!("cargo:rerun-if-changed=../res");
    println!("cargo:rerun-if-env-changed=RC");
    if env::var("CARGO_CFG_TARGET_ENV").as_deref() != Ok("msvc") {
        return;
    }
    let out = PathBuf::from(env::var("OUT_DIR").unwrap());
    let json = fs::read_to_string("../swofty.json").expect("../swofty.json");
    let v: serde_json::Value = serde_json::from_str(&json).expect("swofty.json");
    let ver = v["version"].as_str().expect("swofty.json version").to_string();
    let mut n: Vec<String> = ver.split('.').map(str::to_string).collect();
    n.resize(4, "0".into());
    fs::write(out.join("ver.h"), format!("#define VER_STR \"{ver}\"\r\n#define VER_NUM {}\r\n", n.join(","))).unwrap();
    let Some(rc) = find_rc() else {
        println!("cargo:warning=rc.exe not found (Windows SDK): no version information");
        return;
    };
    let res = out.join("version.res");
    let mut cmd = Command::new(&rc);
    cmd.args(["/nologo", "/I"]).arg(&out);
    // winver.h outside a VS prompt: the SDK headers that match this rc.exe (bin\<ver>\x64 -> Include\<ver>\um, shared)
    if env::var_os("INCLUDE").is_none() {
        if let (Some(ver), Some(root)) = (rc.ancestors().nth(2).and_then(|p| p.file_name()), rc.ancestors().nth(4)) {
            for sub in ["um", "shared"] {
                cmd.arg("/I").arg(root.join("Include").join(ver).join(sub));
            }
        }
    }
    let ok = cmd.arg("/fo").arg(&res).arg("../res/editor.rc")
        .status().map(|s| s.success()).unwrap_or(false);
    assert!(ok, "rc.exe failed on ../res/editor.rc");
    println!("cargo:rustc-link-arg-bins={}", res.display());
}
