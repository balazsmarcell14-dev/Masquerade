@echo off
rem Builds tuner\texel.exe: the Texel tuner, with the engine's evaluation compiled in trace mode.
rem Not part of the engine: masquerade.exe never contains this code.
setlocal
cd /d "%~dp0.."
where cl >nul 2>nul
if %errorlevel%==0 goto :msvc
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :nocompiler
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH goto :nocompiler
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
:msvc
if not exist tuner\build mkdir tuner\build
cl /nologo /std:c++20 /O2 /Oi /Ot /EHsc /DNDEBUG /DMASQ_TRACE /W3 /Isrc tuner\texel.cpp src\bitboard.cpp src\eval.cpp src\movegen.cpp src\position.cpp src\nnue.cpp src\nnue_net.cpp /Fo:tuner\build\ /Fe:tuner\texel.exe
if exist tuner\texel.exe (echo Built tuner\texel.exe) else (exit /b 1)
goto :eof
:nocompiler
echo No MSVC found. With g++: g++ -std=c++20 -O3 -march=native -DMASQ_TRACE -Isrc tuner/texel.cpp src/bitboard.cpp src/eval.cpp src/movegen.cpp src/position.cpp src/nnue.cpp src/nnue_net.cpp -o tuner/texel -pthread
exit /b 1
