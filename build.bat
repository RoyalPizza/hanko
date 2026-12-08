@echo off
setlocal enabledelayedexpansion

rem Builds bin\pdf.exe. "build.bat" for debug, "build.bat release" for optimized.

cd /d "%~dp0"

where cl >nul 2>nul
if not errorlevel 1 goto have_cl

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto no_msvc
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS_PATH=%%i"
if not defined VS_PATH goto no_msvc
rem vcvars64.bat calls vswhere itself and expects it on PATH.
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
call "%VS_PATH%\VC\Auxiliary\Build\vcvars64.bat" >nul
where cl >nul 2>nul
if errorlevel 1 goto no_msvc

:have_cl
if not exist bin mkdir bin
if not exist obj mkdir obj

set COMMON=/nologo /std:c++20 /utf-8 /W4 /WX /we4062 /EHsc /Isrc /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /Fo:obj\ /Fd:obj\
set FLAGS=%COMMON% /Zi /Od /MTd
set LINK_FLAGS=/WX /DEBUG
if "%1"=="release" set FLAGS=%COMMON% /O2 /DNDEBUG /MT
if "%1"=="release" set LINK_FLAGS=/WX

set SOURCES=
for /r src %%f in (*.cpp) do set SOURCES=!SOURCES! "%%f"

cl %FLAGS% %SOURCES% /Fe:bin\pdf.exe /link %LINK_FLAGS%
if errorlevel 1 exit /b 1
exit /b 0

:no_msvc
echo error: MSVC not found. Install Visual Studio with the C++ workload.
exit /b 1
