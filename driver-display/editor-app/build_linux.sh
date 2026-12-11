#!/bin/sh
# 2.3.8-2.3.9: builds the Linux Dash Editor (bin/dd-editor in the package) on Linux or in WSL's Ubuntu. From Windows:
#   wsl -d Ubuntu -u root -- sh editor-app/build_linux.sh
# (run in the driver-display folder). It installs the build tools once (GTK 3 and WebKitGTK 4.1 headers, a C
# compiler, Rust), builds in the Linux home folder (fast; /mnt/c is slow) and copies the program to
# editor-app/target/x86_64-unknown-linux-gnu/release/dd-editor, where package.bat picks it up.
set -e
cd "$(dirname "$0")"
HERE="$(pwd)"
if ! dpkg -s libwebkit2gtk-4.1-dev >/dev/null 2>&1; then
    apt-get update
    DEBIAN_FRONTEND=noninteractive apt-get install -y build-essential pkg-config curl libgtk-3-dev libwebkit2gtk-4.1-dev
fi
if [ ! -x "$HOME/.cargo/bin/cargo" ]; then
    curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh -s -- -y --profile minimal
fi
. "$HOME/.cargo/env"
# a copy of the sources in the Linux home folder: the editor-app crate needs ../editor, ../icon.png, ../swofty.json
# and ../res
SRC="$HOME/dd-src"
rm -rf "$SRC" && mkdir -p "$SRC"
(cd .. && tar --exclude=editor-app/target -cf - editor-app editor res icon.png swofty.json) | tar -xf - -C "$SRC"
cd "$SRC/editor-app"
CARGO_TARGET_DIR="$HOME/dd-target" cargo build --release --target x86_64-unknown-linux-gnu
mkdir -p "$HERE/target/x86_64-unknown-linux-gnu/release"
cp "$HOME/dd-target/x86_64-unknown-linux-gnu/release/dd-editor" "$HERE/target/x86_64-unknown-linux-gnu/release/dd-editor"
echo "built editor-app/target/x86_64-unknown-linux-gnu/release/dd-editor"
