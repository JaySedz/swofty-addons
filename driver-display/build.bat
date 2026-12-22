@echo off
rem Builds native\driver_display.dll. Needs Visual Studio 2022 or later with "Desktop development with C++".
rem The UI files in ui\ are built separately by tools\build_ui.py (Python 3), from the game's own files.
setlocal
cd /d "%~dp0"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
if not defined VS (echo Visual Studio not found & exit /b 1)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist build mkdir build
rem 2.3.5: version information (Properties > Details) from swofty.json's version
powershell -NoProfile -ExecutionPolicy Bypass -File tools\version_h.ps1 . build\ver.h || exit /b 1
rc /nologo /Ibuild /fo build\dll.res res\dll.rc || exit /b 1
set FLAGS=/nologo /utf-8 /std:c++latest /Zc:preprocessor /permissive- /EHsc /O2 /W3 /MT /D_CRT_SECURE_NO_WARNINGS /DNOMINMAX /DWIN32_LEAN_AND_MEAN
cl %FLAGS% /LD /Ibuild /Inative\include native\src\driver_display.cpp build\dll.res /Fobuild\ /Fe:native\driver_display.dll /link /NOLOGO /IMPLIB:build\driver_display.lib || exit /b 1
del /q native\driver_display.exp native\variant.txt 2>nul
echo built native\driver_display.dll
