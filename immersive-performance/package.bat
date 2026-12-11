@echo off
rem Packs the addon as dist\sedz.immersive-performance.swoftyaddon (swofty.json at the zip root).
setlocal
cd /d "%~dp0"
if not exist native\immersive_performance.dll (echo native\immersive_performance.dll is missing: run build.bat & exit /b 1)
if exist build\pkg rmdir /s /q build\pkg
mkdir build\pkg\native
copy /y native\immersive_performance.dll build\pkg\native\ >nul
copy /y swofty.json build\pkg\ >nul
copy /y README.md build\pkg\ >nul
copy /y LICENSE build\pkg\ >nul
copy /y icon.png build\pkg\ >nul
mkdir build\pkg\db
copy /y db\regulations.json build\pkg\db\ >nul
copy /y db\regulations_every.json build\pkg\db\ >nul
if not exist dist mkdir dist
if exist dist\sedz.immersive-performance.swoftyaddon del /q dist\sedz.immersive-performance.swoftyaddon
powershell -NoProfile -Command "Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem; $root = (Resolve-Path 'build\pkg').Path; $zip = [IO.Compression.ZipFile]::Open((Join-Path (Get-Location) 'dist\sedz.immersive-performance.swoftyaddon'), 'Create'); try { Get-ChildItem -Path $root -Recurse -File | ForEach-Object { $name = $_.FullName.Substring($root.Length + 1).Replace('\', '/'); [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $_.FullName, $name) } } finally { $zip.Dispose() }" || exit /b 1
echo packed dist\sedz.immersive-performance.swoftyaddon
