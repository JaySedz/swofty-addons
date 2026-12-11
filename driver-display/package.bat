@echo off
rem Packs the addon as dist\sedz.driver-display.swoftyaddon (swofty.json at the zip root).
rem Run tools\build_ui.py and build.bat first.
setlocal
cd /d "%~dp0"
if not exist native\driver_display.dll (echo native\driver_display.dll is missing: run build.bat & exit /b 1)
if not exist erp\driver_display.json (echo erp\driver_display.json is missing: run tools\build_all.py & exit /b 1)
set "OUT=dist\sedz.driver-display.swoftyaddon"
if exist build\pkg rmdir /s /q build\pkg
mkdir build\pkg\native build\pkg\ui build\pkg\erp
copy /y swofty.json build\pkg\ >nul
copy /y README.md build\pkg\ >nul
copy /y LICENSE build\pkg\ >nul
copy /y icon.png build\pkg\ >nul
copy /y native\driver_display.dll build\pkg\native\ >nul
rem 2.0.4: the launcher helper (the Custom screen: Dash Editor layouts built at Play)
if not exist helper\target\release\driver-display-helper.exe (echo the helper is missing: run cargo build --release in helper & exit /b 1)
mkdir build\pkg\bin
copy /y helper\target\release\driver-display-helper.exe build\pkg\bin\ >nul
rem 2.0.6: the Dash Editor in its own window (editor-app\, opened from the Driver Display page)
if not exist editor-app\target\release\dd-editor.exe (echo the Dash Editor is missing: run cargo build --release in editor-app & exit /b 1)
copy /y editor-app\target\release\dd-editor.exe build\pkg\bin\ >nul
rem 2.3.15: the editor page beside it (dd-editor reads it from there, so editor-only changes need no new exe)
copy /y editor\dash-editor.html build\pkg\bin\ >nul
rem 2.0.7: the editor's built-in screen font (Titillium Web Bold) and its licence
copy /y editor\fonts\OFL-TitilliumWeb.txt build\pkg\bin\ >nul
rem 2.3.8: the Linux helper (cargo build --release --target x86_64-unknown-linux-musl in helper: a static binary, built
rem here with Rust's own linker, see helper\.cargo\config.toml) and its label font, as Linux has no Bahnschrift
set "LNX=helper\target\x86_64-unknown-linux-musl\release\driver-display-helper"
if not exist %LNX% (echo the Linux helper is missing: run cargo build --release --target x86_64-unknown-linux-musl in helper & exit /b 1)
copy /y %LNX% build\pkg\bin\ >nul
copy /y editor\fonts\TitilliumWeb-Bold.ttf build\pkg\bin\ >nul
rem 2.3.8: the Linux Dash Editor, when it has been built on Linux (editor-app, see README)
if exist editor-app\target\x86_64-unknown-linux-gnu\release\dd-editor copy /y editor-app\target\x86_64-unknown-linux-gnu\release\dd-editor build\pkg\bin\ >nul
rem 2.0.0: every built screen's folder (ui\<screen>: its layout, template, textures, clips; not its ops.json)
for /d %%S in (ui\*) do if exist %%S\lcd_display.idf (
  mkdir build\pkg\%%S build\pkg\%%S\tex
  copy /y %%S\lcd_display.idf build\pkg\%%S\ >nul
  copy /y %%S\race_assets_f1.ui build\pkg\%%S\ >nul
  if exist %%S\preview.png copy /y %%S\preview.png build\pkg\%%S\ >nul
  rem 2.2.3: the animation string table with the deployment bar holder's name
  if exist %%S\lcd_anim_strings.anst copy /y %%S\lcd_anim_strings.anst build\pkg\%%S\ >nul
  copy /y %%S\tex\* build\pkg\%%S\tex\ >nul
  if exist %%S\clips\* (mkdir build\pkg\%%S\clips & copy /y %%S\clips\* build\pkg\%%S\clips\ >nul)
)
rem 2.2.4: the Setup Instructions tab's screenshots (the helper shows ui\setup\step_<n>.png)
mkdir build\pkg\ui\setup
copy /y setup\*.png build\pkg\ui\setup\ >nul
rem 2.0.6: the screen list for the Driver Display page; the helper sends the chosen screen's ops from erp\driver_display.json
if not exist ui\screens.json (echo ui\screens.json is missing: run tools\build_all.py & exit /b 1)
copy /y ui\screens.json build\pkg\ui\ >nul
copy /y erp\driver_display.json build\pkg\erp\ >nul
copy /y erp\*.bin build\pkg\erp\ >nul
rem 1.3.5: every file the launcher ops name must be in the package (1.3.2-1.3.4 left out erp\ferrari25_screen_vb3.bin)
powershell -NoProfile -Command "$ops = (Get-Content -Raw 'erp\driver_display.json' | ConvertFrom-Json).ops; $miss = @(); foreach ($o in $ops) { foreach ($f in @($o.source) + @($o.sources)) { if ($f -and $f -is [string] -and -not (Test-Path (Join-Path 'build\pkg' $f))) { $miss += $f } } }; if ($miss.Count) { Write-Host ('missing from the package: ' + (($miss | Select-Object -Unique) -join ', ')); exit 1 }" || exit /b 1
if not exist dist mkdir dist
if exist %OUT% del /q %OUT%
powershell -NoProfile -Command "Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem; $root = (Resolve-Path 'build\pkg').Path; $zip = [IO.Compression.ZipFile]::Open((Join-Path (Get-Location) '%OUT%'), 'Create'); try { Get-ChildItem -Path $root -Recurse -File | ForEach-Object { $name = $_.FullName.Substring($root.Length + 1).Replace('\', '/'); [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $_.FullName, $name) } } finally { $zip.Dispose() }" || exit /b 1
echo packed %OUT%
