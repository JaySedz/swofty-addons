@echo off
rem Builds Podium Team Member: the scenes from the game's files (Python 3, game closed), the dll (build.bat), then
rem packs dist\sedz.podium-team-member.swoftyaddon. F1_25 = the game folder if not E:\Steam\steamapps\common\F1 25.
setlocal
cd /d "%~dp0"
python tools\build.py || exit /b 1
call "%~dp0build.bat" || exit /b 1
if exist build\pkg rmdir /s /q build\pkg
mkdir build\pkg\native
copy /y native\podium_team_member.dll build\pkg\native\ >nul
for %%f in (swofty.json README.md LICENSE icon.png) do copy /y %%f build\pkg\ >nul
xcopy /e /i /q /y erp build\pkg\erp >nul
if not exist dist mkdir dist
if exist dist\sedz.podium-team-member.swoftyaddon del /q dist\sedz.podium-team-member.swoftyaddon
powershell -NoProfile -Command "Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem; $root = (Resolve-Path 'build\pkg').Path; $zip = [IO.Compression.ZipFile]::Open((Join-Path (Get-Location) 'dist\sedz.podium-team-member.swoftyaddon'), 'Create'); try { Get-ChildItem -Path $root -Recurse -File | ForEach-Object { $name = $_.FullName.Substring($root.Length + 1).Replace('\', '/'); [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $_.FullName, $name) } } finally { $zip.Dispose() }" || exit /b 1
echo packed dist\sedz.podium-team-member.swoftyaddon
