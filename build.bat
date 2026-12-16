@echo off
rem Builds masquerade.exe. Uses g++ or clang++ if on PATH, otherwise MSVC (found via vswhere).
setlocal
cd /d "%~dp0"

where g++ >nul 2>nul
if %errorlevel%==0 goto :gcc
where clang++ >nul 2>nul
if %errorlevel%==0 goto :clang
where cl >nul 2>nul
if %errorlevel%==0 goto :msvc

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :nocompiler
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH goto :nocompiler
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul

:msvc
echo Building with MSVC...
if not exist build mkdir build
cl /nologo /std:c++20 /O2 /Oi /Ot /GL /arch:AVX2 /EHsc /DNDEBUG /W3 /Isrc src\*.cpp /Fo:build\ /Fe:masquerade.exe /link /LTCG
goto :end

:gcc
echo Building with g++...
g++ -std=c++20 -O3 -march=native -flto -DNDEBUG -pthread src\*.cpp -o masquerade.exe
goto :end

:clang
echo Building with clang++...
clang++ -std=c++20 -O3 -march=native -flto -DNDEBUG src\*.cpp -o masquerade.exe
goto :end

:nocompiler
echo No C++ compiler found. Install Visual Studio (Desktop development with C++), MSYS2 g++ or LLVM clang.
exit /b 1

:end
if exist masquerade.exe (echo Built masquerade.exe) else (exit /b 1)
