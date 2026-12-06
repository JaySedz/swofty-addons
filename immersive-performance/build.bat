@echo off
rem Builds native\immersive_performance.dll. Needs Visual Studio 2022 or later with "Desktop development with C++".
setlocal
cd /d "%~dp0"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
if not defined VS (echo Visual Studio not found & exit /b 1)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist build mkdir build
set FLAGS=/nologo /utf-8 /std:c++latest /Zc:preprocessor /permissive- /EHsc /O2 /W3 /MT /D_CRT_SECURE_NO_WARNINGS /DNOMINMAX /DWIN32_LEAN_AND_MEAN
cl %FLAGS% /LD /Inative\include native\src\immersive_performance.cpp /Fobuild\ /Fe:native\immersive_performance.dll /link /NOLOGO /IMPLIB:build\immersive_performance.lib || exit /b 1
del /q native\immersive_performance.exp 2>nul
echo built native\immersive_performance.dll
