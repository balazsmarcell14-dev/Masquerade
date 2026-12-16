@echo off
rem Builds nnue\convert.exe, the training-data converter. Not part of the engine.
setlocal
cd /d "%~dp0.."
where cl >nul 2>nul
if %errorlevel%==0 goto :msvc
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH (echo No MSVC found. & exit /b 1)
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
:msvc
if not exist nnue\build mkdir nnue\build
cl /nologo /std:c++20 /O2 /Oi /EHsc /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /W3 /Isrc nnue\convert.cpp src\bitboard.cpp src\position.cpp src\movegen.cpp /Fo:nnue\build\ /Fe:nnue\convert.exe
if exist nnue\convert.exe (echo Built nnue\convert.exe) else (exit /b 1)
