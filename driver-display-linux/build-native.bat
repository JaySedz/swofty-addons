@echo off
setlocal
cd /d "%~dp0"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
if not defined VS exit /b 1
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "DD=..\driver-display"
powershell -NoProfile -ExecutionPolicy Bypass -File "%DD%\tools\version_h.ps1" . build\ver.h || exit /b 1
rc /nologo /Ibuild /I"%DD%\res" /fo build\dll.res "%DD%\res\dll.rc" || exit /b 1
cl /nologo /utf-8 /std:c++latest /Zc:preprocessor /permissive- /EHsc /O2 /W3 /MT /D_CRT_SECURE_NO_WARNINGS /DNOMINMAX /DWIN32_LEAN_AND_MEAN /I"%DD%\native\include" /I"%DD%\native\src" build\driver_display.cpp /LD build\dll.res /Fobuild\ /Fe:build\driver_display.dll /link /NOLOGO /IMPLIB:build\driver_display.lib || exit /b 1
