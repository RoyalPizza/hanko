@echo off
setlocal enabledelayedexpansion

rem Builds bin\hanko-cli.exe (command line) and bin\hanko.exe (viewer).
rem "build.bat" for debug, "build.bat release" for optimized.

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
del /q obj\*.obj 2>nul

set DEFINES=/DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE
set COMMON=/nologo /std:c++20 /utf-8 /EHsc /Isrc %DEFINES% /Fo:obj\ /Fd:obj\
set MODE=/Zi /Od /MTd
set LINK_FLAGS=/nologo /WX /DEBUG
if "%1"=="release" set MODE=/O2 /DNDEBUG /MT
if "%1"=="release" set LINK_FLAGS=/nologo /WX
set OURS=%COMMON% %MODE% /W4 /WX /we4062
set IMGUI_INCLUDE=/external:I third-party\imgui /external:I third-party\imgui\backends /external:W0

rem Every .cpp under src: src\cli is the CLI, src\gui the viewer, everything else is shared.
set SHARED=
set SHARED_OBJ=
set CLI=
set CLI_OBJ=
set GUI=
set GUI_OBJ=
if exist obj\names.txt del obj\names.txt
for /r src %%f in (*.cpp) do (
    set "FILE=%%f"
    echo %%~nf>>obj\names.txt
    if not "!FILE:\src\cli\=!"=="!FILE!" (
        set CLI=!CLI! "%%f"
        set CLI_OBJ=!CLI_OBJ! obj\%%~nf.obj
    ) else if not "!FILE:\src\gui\=!"=="!FILE!" (
        set GUI=!GUI! "%%f"
        set GUI_OBJ=!GUI_OBJ! obj\%%~nf.obj
    ) else (
        set SHARED=!SHARED! "%%f"
        set SHARED_OBJ=!SHARED_OBJ! obj\%%~nf.obj
    )
)

rem Every object file goes to obj\ by file name, so names must be unique across src.
for /f "usebackq delims=" %%n in ("obj\names.txt") do (
    set COUNT=0
    for /f "usebackq delims=" %%m in ("obj\names.txt") do (
        if /i "%%n"=="%%m" set /a COUNT+=1
    )
    if !COUNT! gtr 1 (
        echo error: more than one source file is named %%n.cpp; names must be unique across src
        exit /b 1
    )
)

set IMGUI=third-party\imgui\imgui.cpp third-party\imgui\imgui_draw.cpp third-party\imgui\imgui_tables.cpp third-party\imgui\imgui_widgets.cpp third-party\imgui\backends\imgui_impl_win32.cpp third-party\imgui\backends\imgui_impl_dx11.cpp
set IMGUI_OBJ=obj\imgui.obj obj\imgui_draw.obj obj\imgui_tables.obj obj\imgui_widgets.obj obj\imgui_impl_win32.obj obj\imgui_impl_dx11.obj

rem Icon, version info and manifest (src\app.rc via cli.rc / gui.rc); the viewer's also holds
rem the toolbar icon font. Paths in them are from the repo root. The manifest comes from there,
rem so the linker must not make its own (/MANIFEST:NO).
rc /nologo /I src /fo obj\cli.res src\cli\cli.rc
if errorlevel 1 exit /b 1
rc /nologo /I src /fo obj\gui.res src\gui\gui.rc
if errorlevel 1 exit /b 1

cl /c %OURS% %SHARED% %CLI%
if errorlevel 1 exit /b 1
cl /c %OURS% %IMGUI_INCLUDE% %GUI%
if errorlevel 1 exit /b 1
rem Vendored code: warnings off, never fails the build on them.
cl /c %COMMON% %MODE% /W0 /Ithird-party\imgui %IMGUI%
if errorlevel 1 exit /b 1

link %LINK_FLAGS% /SUBSYSTEM:CONSOLE /MANIFEST:NO /OUT:bin\hanko-cli.exe %SHARED_OBJ% %CLI_OBJ% obj\cli.res
if errorlevel 1 exit /b 1
link %LINK_FLAGS% /SUBSYSTEM:WINDOWS /MANIFEST:NO /OUT:bin\hanko.exe %SHARED_OBJ% %GUI_OBJ% %IMGUI_OBJ% obj\gui.res user32.lib gdi32.lib d3d11.lib dxgi.lib d3dcompiler.lib comdlg32.lib shell32.lib dwmapi.lib
if errorlevel 1 exit /b 1
exit /b 0

:no_msvc
echo error: MSVC not found. Install Visual Studio with the C++ workload.
exit /b 1
