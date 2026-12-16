@echo off
rem Builds Immersive Celebrations: the scene and sequences from the game's pitstop.erp (Python 3; F1_25 = the game folder
rem if it is not E:\Steam\steamapps\common\F1 25), then packs dist\sedz.immersive-celebrations.swoftyaddon.
setlocal
cd /d "%~dp0"
python tools\build.py || exit /b 1
if exist build\pkg rmdir /s /q build\pkg
mkdir build\pkg
copy /y swofty.json build\pkg\ >nul
copy /y README.md build\pkg\ >nul
copy /y LICENSE build\pkg\ >nul
copy /y icon.png build\pkg\ >nul
xcopy /e /i /q /y erp build\pkg\erp >nul
if not exist dist mkdir dist
if exist dist\sedz.immersive-celebrations.swoftyaddon del /q dist\sedz.immersive-celebrations.swoftyaddon
rem Write "erp/x" entry names (the zip standard), not the "erp\x" that Compress-Archive in PowerShell 5.1 writes.
powershell -NoProfile -Command "Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem; $root = (Resolve-Path 'build\pkg').Path; $zip = [IO.Compression.ZipFile]::Open((Join-Path (Get-Location) 'dist\sedz.immersive-celebrations.swoftyaddon'), 'Create'); try { Get-ChildItem -Path $root -Recurse -File | ForEach-Object { $name = $_.FullName.Substring($root.Length + 1).Replace('\', '/'); [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $_.FullName, $name) } } finally { $zip.Dispose() }" || exit /b 1
echo packed dist\sedz.immersive-celebrations.swoftyaddon
