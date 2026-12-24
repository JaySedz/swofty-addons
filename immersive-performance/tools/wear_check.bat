@echo off
rem Builds and runs the wear checks (not part of the addon).
setlocal
cd /d "%~dp0"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if not exist ..\build mkdir ..\build
cl /nologo /std:c++latest /EHsc /O2 /W3 /DNOMINMAX wear_check.cpp /Fo..\build\ /Fe:..\build\wear_check.exe || exit /b 1
..\build\wear_check.exe
