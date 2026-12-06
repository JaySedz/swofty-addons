@echo off
rem Packs the addon as dist\sedz.immersive-starts.swoftyaddon (swofty.json at the zip root).
setlocal
cd /d "%~dp0"
if not exist native\immersive_starts.dll (echo native\immersive_starts.dll is missing: run build.bat & exit /b 1)
if exist build\pkg rmdir /s /q build\pkg
mkdir build\pkg\native
copy /y native\immersive_starts.dll build\pkg\native\ >nul
copy /y swofty.json build\pkg\ >nul
rem the HUD editor rows for the alert cards, each only while its overlay addon is on
if not exist build\pkg\hud mkdir build\pkg\hud
copy /y hud\*.json build\pkg\hud\ >nul
copy /y README.md build\pkg\ >nul
copy /y LICENSE build\pkg\ >nul
copy /y icon.png build\pkg\ >nul
if not exist dist mkdir dist
if exist dist\sedz.immersive-starts.swoftyaddon del /q dist\sedz.immersive-starts.swoftyaddon
powershell -NoProfile -Command "Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem; $root = (Resolve-Path 'build\pkg').Path; $zip = [IO.Compression.ZipFile]::Open((Join-Path (Get-Location) 'dist\sedz.immersive-starts.swoftyaddon'), 'Create'); try { Get-ChildItem -Path $root -Recurse -File | ForEach-Object { $name = $_.FullName.Substring($root.Length + 1).Replace('\', '/'); [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $_.FullName, $name) } } finally { $zip.Dispose() }" || exit /b 1
echo packed dist\sedz.immersive-starts.swoftyaddon
