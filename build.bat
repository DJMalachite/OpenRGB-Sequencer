@echo off
setlocal enabledelayedexpansion
::---------------------------------------------------------------------------
:: Build for OpenRGBSequencerPlugin
::   Qt 6.8.3 msvc2022_64 + VS 2022 Build Tools, jom when present.
::
::   Usage:  build.bat [clean]
::   Output: release\OpenRGBSequencerPlugin.dll
::---------------------------------------------------------------------------

set "QT_DIR=C:\Qt\6.8.3\msvc2022_64"
set "JOM=C:\Qt\jom\jom.exe"
set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat"
set "REPO=%~dp0"
if "%REPO:~-1%"=="\" set "REPO=%REPO:~0,-1%"

if not exist "%QT_DIR%\bin\qmake.exe" (
    echo ERROR: qmake not found at "%QT_DIR%\bin\qmake.exe"
    exit /b 1
)
if not exist "%VCVARS%" (
    echo ERROR: vcvarsall.bat not found at "%VCVARS%"
    exit /b 1
)

call "%VCVARS%" x64 >nul
if errorlevel 1 (
    echo ERROR: vcvarsall failed.
    exit /b 1
)

set "PATH=%QT_DIR%\bin;%PATH%"
cd /d "%REPO%"
if errorlevel 1 exit /b 1

if exist "%JOM%" (
    set "MAKE_CMD=%JOM%"
) else (
    set "MAKE_CMD=nmake"
)

if "%1"=="clean" (
    echo [i] Cleaning...
    if exist Makefile nmake distclean >nul 2>&1
    if exist release rmdir /s /q release
    if exist _intermediate_release rmdir /s /q _intermediate_release
)

echo [i] Running qmake...
qmake OpenRGBSequencerPlugin.pro CONFIG-=debug_and_release CONFIG+=release
if errorlevel 1 (
    echo ERROR: qmake failed.
    exit /b 1
)

echo [i] Building with %MAKE_CMD% ...
"%MAKE_CMD%"
if errorlevel 1 (
    echo ERROR: build failed.
    exit /b 1
)

if not exist "release\OpenRGBSequencerPlugin.dll" (
    echo ERROR: build reported success but release\OpenRGBSequencerPlugin.dll is missing.
    exit /b 1
)

echo.
echo BUILD OK: %REPO%\release\OpenRGBSequencerPlugin.dll
exit /b 0
