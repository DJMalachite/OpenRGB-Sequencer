@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul
cd /d "%~dp0"
"C:\Qt\6.8.3\msvc2022_64\bin\qmake.exe" fxtest.pro CONFIG+=release || exit /b 1
if exist "C:\Qt\jom\jom.exe" ("C:\Qt\jom\jom.exe" /S) else (nmake /nologo)
if errorlevel 1 (echo FXTEST BUILD FAILED& exit /b 1)
echo FXTEST BUILD OK
