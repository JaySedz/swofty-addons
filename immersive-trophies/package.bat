@echo off
rem Builds Immersive Podiums (id sedz.immersive-trophies): the engine's own trophy pack (pack\, from trophies.json and the game's files; Python 3
rem with numpy and Pillow, game closed), the launcher helper (bin\immersive-trophies.exe; Rust), then packs
rem dist\sedz.immersive-trophies.swoftyaddon. F1_25 = the game folder if it is not E:\Steam\steamapps\common\F1 25.
setlocal
cd /d "%~dp0"
python tools\build_pack.py trophies.json pack || exit /b 1
cargo build --release --manifest-path helper\Cargo.toml || exit /b 1
if not exist bin mkdir bin
copy /y helper\target\release\immersive-trophies.exe bin\ >nul || exit /b 1
if exist build\pkg rmdir /s /q build\pkg
mkdir build\pkg
copy /y swofty.json build\pkg\ >nul
copy /y registry.json build\pkg\ >nul
copy /y README.md build\pkg\ >nul
copy /y LICENSE build\pkg\ >nul
copy /y icon.png build\pkg\ >nul
xcopy /e /i /q /y pack build\pkg\pack >nul
rem The shipped copy's textures are streamed: 256 x 256 in the podium archive, the larger sizes in mipmaps\ (erp\mipmaps.json).
if not exist build\lz4pack.exe rustc -O tools\lz4pack.rs -o build\lz4pack.exe || exit /b 1
python tools\stream_textures.py build\pkg\pack build\pkg\mipmaps || exit /b 1
xcopy /e /i /q /y bin build\pkg\bin >nul
rem The podium team member: made by tools\build_faces.py (erp\) and build_native.bat (the dll).
xcopy /e /i /q /y erp build\pkg\erp >nul || exit /b 1
rem The engineers of season addons' teams: made by tools\build_engineers.py.
xcopy /e /i /q /y assets build\pkg\assets >nul || exit /b 1
mkdir build\pkg\native
copy /y native\podium_team_member.dll build\pkg\native\ >nul || exit /b 1
if not exist dist mkdir dist
if exist dist\sedz.immersive-trophies.swoftyaddon del /q dist\sedz.immersive-trophies.swoftyaddon
rem Write "pack/x" entry names (the zip standard), not the "pack\x" that Compress-Archive in PowerShell 5.1 writes.
powershell -NoProfile -Command "Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem; $root = (Resolve-Path 'build\pkg').Path; $zip = [IO.Compression.ZipFile]::Open((Join-Path (Get-Location) 'dist\sedz.immersive-trophies.swoftyaddon'), 'Create'); try { Get-ChildItem -Path $root -Recurse -File | ForEach-Object { $name = $_.FullName.Substring($root.Length + 1).Replace('\', '/'); [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $_.FullName, $name) } } finally { $zip.Dispose() }" || exit /b 1
echo packed dist\sedz.immersive-trophies.swoftyaddon
